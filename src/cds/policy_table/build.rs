use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::{env, error::Error, fmt::Write, fs, path::PathBuf};

const MAX_RULES: usize = 64;
const POLICY_ENV: &str = "CDS_GATEWAY_POLICY";

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Policy {
    version: u32,
    default: DefaultDecision,
    #[serde(default)]
    allow: Vec<Rule>,
    release: Option<Release>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Release {
    holding_registers: HoldingRegisterRelease,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct HoldingRegisterRelease {
    default: DefaultDecision,
    #[serde(default)]
    allow: Vec<RegisterRelease>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct RegisterRelease {
    register: u16,
    min_value: u16,
    max_value: u16,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum DefaultDecision {
    Deny,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Rule {
    operation: Operation,
    first_register: u16,
    last_register: u16,
    max_quantity: u16,
    min_value: Option<u16>,
    max_value: Option<u16>,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Operation {
    ReadCoils,
    ReadDiscreteInputs,
    ReadHoldingRegisters,
    ReadInputRegisters,
    WriteSingleCoil,
    WriteMultipleCoils,
    WriteSingleRegister,
    WriteMultipleRegisters,
}

impl Operation {
    fn limits(&self) -> (u8, u16) {
        match self {
            Self::ReadCoils => (1, 2000),
            Self::ReadDiscreteInputs => (2, 2000),
            Self::ReadHoldingRegisters => (3, 125),
            Self::ReadInputRegisters => (4, 125),
            Self::WriteSingleCoil => (5, 1),
            Self::WriteMultipleCoils => (15, 1968),
            Self::WriteSingleRegister => (6, 1),
            Self::WriteMultipleRegisters => (16, 123),
        }
    }

    fn value_limit(&self) -> Option<u16> {
        match self {
            Self::WriteSingleCoil | Self::WriteMultipleCoils => Some(1),
            Self::WriteSingleRegister | Self::WriteMultipleRegisters => Some(u16::MAX),
            _ => None,
        }
    }
}

fn compile(source: &str) -> Result<String, Box<dyn Error>> {
    let Policy {
        version,
        default: DefaultDecision::Deny,
        allow,
        release,
    } = toml::from_str(source)?;
    if version != 1 {
        return Err(format!("unsupported policy version {version}").into());
    }
    if allow.len() > MAX_RULES {
        return Err(format!("a policy can contain at most {MAX_RULES} allow rules").into());
    }

    let mut generated = String::from("const RULES: &[Rule] = &[\n");
    for (index, rule) in allow.iter().enumerate() {
        let (function, limit) = rule.operation.limits();
        if rule.first_register > rule.last_register {
            return Err(format!("allow rule {} has a reversed register range", index + 1).into());
        }
        let width = u32::from(rule.last_register) - u32::from(rule.first_register) + 1;
        if !(1..=limit).contains(&rule.max_quantity) || u32::from(rule.max_quantity) > width {
            return Err(format!(
                "allow rule {} has a max_quantity outside 1..={}",
                index + 1,
                width.min(u32::from(limit)),
            )
            .into());
        }
        let values = if rule.min_value.is_some() || rule.max_value.is_some() {
            let max = rule.operation.value_limit().ok_or_else(|| {
                format!("allow rule {} specifies value limits for a read", index + 1)
            })?;
            let lower = rule.min_value.unwrap_or(0);
            let upper = rule.max_value.unwrap_or(max);
            if lower > upper || upper > max {
                return Err(format!(
                    "allow rule {} has invalid value limits (expected 0..={max})",
                    index + 1
                )
                .into());
            }
            Some((lower, upper))
        } else {
            None
        };
        writeln!(
            generated,
            "    Rule {{ function: {function}, first: {}, last: {}, max_quantity: {}, values: {values:?} }},",
            rule.first_register, rule.last_register, rule.max_quantity,
        )?;
    }
    generated.push_str("];\n");
    if let Some(release) = release {
        let HoldingRegisterRelease {
            default: DefaultDecision::Deny,
            mut allow,
        } = release.holding_registers;
        if allow.len() > MAX_RULES {
            return Err(format!(
                "at most {MAX_RULES} holding-register release rules are supported"
            )
            .into());
        }
        allow.sort_by_key(|rule| rule.register);
        generated.push_str("const HOLDING_RELEASE: Option<&[ReleaseRule]> = Some(&[\n");
        let mut previous = None;
        for rule in allow {
            if previous == Some(rule.register) {
                return Err(format!(
                    "duplicate holding-register release rule for {}",
                    rule.register
                )
                .into());
            }
            if rule.min_value > rule.max_value {
                return Err(format!(
                    "reversed release value range for register {}",
                    rule.register
                )
                .into());
            }
            writeln!(
                generated,
                "    ReleaseRule {{ register: {}, min: {}, max: {} }},",
                rule.register, rule.min_value, rule.max_value
            )?;
            previous = Some(rule.register);
        }
        generated.push_str("]);\n");
    } else {
        generated.push_str("const HOLDING_RELEASE: Option<&[ReleaseRule]> = None;\n");
    }
    Ok(generated)
}

fn main() -> Result<(), Box<dyn Error>> {
    println!("cargo:rerun-if-env-changed={POLICY_ENV}");
    let policy = match env::var_os(POLICY_ENV) {
        Some(path) => PathBuf::from(path),
        None if env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("cheriotrtos") => {
            return Err(format!("{POLICY_ENV} must select a policy for CHERIoT").into());
        }
        None => {
            PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../cds_demo/policies/read-only.toml")
        }
    };
    println!("cargo:rerun-if-changed={}", policy.display());
    let source =
        fs::read_to_string(&policy).map_err(|err| format!("{}: {err}", policy.display()))?;
    let generated = compile(&source).map_err(|err| format!("{}: {err}", policy.display()))?;
    let out_dir = PathBuf::from(env::var_os("OUT_DIR").ok_or("Cargo did not set OUT_DIR")?);
    fs::write(out_dir.join("policy.rs"), generated)?;
    println!(
        "cargo:warning=Gateway policy {} (SHA-256 {:x})",
        policy.display(),
        Sha256::digest(source)
    );
    Ok(())
}
