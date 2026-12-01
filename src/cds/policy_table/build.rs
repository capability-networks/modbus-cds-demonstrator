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
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Operation {
    ReadCoils,
    ReadDiscreteInputs,
    ReadHoldingRegisters,
    ReadInputRegisters,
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
            Self::WriteSingleRegister => (6, 1),
            Self::WriteMultipleRegisters => (16, 123),
        }
    }
}

fn compile(source: &str) -> Result<String, Box<dyn Error>> {
    let Policy {
        version,
        default: DefaultDecision::Deny,
        allow,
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
        writeln!(
            generated,
            "    Rule {{ function: {function}, first: {}, last: {}, max_quantity: {} }},",
            rule.first_register, rule.last_register, rule.max_quantity,
        )?;
    }
    generated.push_str("];\n");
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
