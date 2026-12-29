#![cfg_attr(target_os = "cheriotrtos", no_std)]

mod evaluator;
#[cfg(kani)]
mod proofs;
use evaluator::{Rule, allows};

include!(concat!(env!("OUT_DIR"), "/policy.rs"));

#[unsafe(no_mangle)]
unsafe extern "C" fn modbus_table_allow(
    function: u8,
    start: u16,
    quantity: u16,
    values: *const [u16; 123],
) -> bool {
    // The decision compartment passes the fixed-size value array from the
    // operation that the enforcement point validated and copied.
    let values = unsafe { &*values };
    allows(RULES, function, start, quantity, values)
}

struct ReleaseRule {
    register: u16,
    min: u16,
    max: u16,
}

#[unsafe(no_mangle)]
unsafe extern "C" fn modbus_table_release_holding(
    start: u16,
    quantity: u16,
    values: *const [u16; 125],
) -> bool {
    let Some(rules) = HOLDING_RELEASE else {
        return true;
    };
    // Enforcement supplies a bounded, read-only ModbusReply with 125 value slots.
    let values = unsafe { &*values };
    let Some(reply) = values.get(..usize::from(quantity)) else {
        return false;
    };
    !reply.is_empty()
        && reply.iter().enumerate().all(|(offset, &value)| {
            let Some(register) = start.checked_add(offset as u16) else {
                return false;
            };
            rules
                .iter()
                .any(|rule| rule.register == register && (rule.min..=rule.max).contains(&value))
        })
}

#[cfg(target_os = "cheriotrtos")]
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    // Fault the policy decision compartment if the runtime ever panics.
    unsafe { core::arch::asm!("unimp", options(noreturn, nomem, nostack)) }
}

#[cfg(test)]
mod tests {
    use super::{Rule, allows};

    const READ: Rule = Rule {
        function: 3,
        first: 0,
        last: 15,
        max_quantity: 16,
        values: None,
    };

    #[test]
    fn enforces_operation_range_and_quantity() {
        for (function, start, quantity, expected) in [
            (3, 0, 16, true),
            (3, 15, 1, true),
            (3, 15, 2, false),
            (3, 0, 0, false),
            (3, u16::MAX, 2, false),
            (6, 0, 1, false),
            (16, 0, 2, false),
        ] {
            assert_eq!(allows(&[READ], function, start, quantity, &[]), expected);
        }
    }

    #[test]
    fn one_rule_must_cover_the_whole_request() {
        let rules = [
            Rule {
                last: 7,
                max_quantity: 4,
                ..READ
            },
            Rule {
                first: 8,
                max_quantity: 8,
                ..READ
            },
        ];
        assert!(allows(&rules, 3, 4, 4, &[]));
        assert!(allows(&rules, 3, 8, 8, &[]));
        assert!(!allows(&rules, 3, 0, 5, &[]));
        assert!(!allows(&rules, 3, 7, 2, &[]));
        assert!(!allows(&[], 3, 0, 1, &[]));
    }

    #[test]
    fn read_rules_do_not_cross_address_spaces() {
        for permitted in 1..=4 {
            let rule = Rule {
                function: permitted,
                ..READ
            };
            for requested in 1..=4 {
                assert_eq!(
                    allows(core::slice::from_ref(&rule), requested, 4, 1, &[]),
                    permitted == requested
                );
            }
        }
    }

    #[test]
    fn all_values_must_match_one_rule() {
        let mut rule = Rule {
            function: 16,
            values: Some((10, 20)),
            ..READ
        };
        assert!(allows(
            core::slice::from_ref(&rule),
            16,
            0,
            3,
            &[10, 20, 15]
        ));
        assert!(!allows(
            core::slice::from_ref(&rule),
            16,
            0,
            3,
            &[10, 20, 21]
        ));
        assert!(!allows(core::slice::from_ref(&rule), 16, 0, 3, &[10, 20]));
        rule.function = 15;
        rule.last = 16;
        rule.max_quantity = 17;
        rule.values = Some((0, 0));
        assert!(allows(core::slice::from_ref(&rule), 15, 0, 17, &[0, 0]));
        assert!(!allows(core::slice::from_ref(&rule), 15, 0, 17, &[0, 1]));
        rule.function = 5;
        assert!(allows(core::slice::from_ref(&rule), 5, 0, 1, &[0]));
        assert!(!allows(core::slice::from_ref(&rule), 5, 0, 1, &[1]));
    }

    #[test]
    fn writes_require_explicit_rules() {
        let rules = [Rule {
            function: 6,
            first: 15,
            last: 15,
            max_quantity: 1,
            values: None,
        }];
        assert!(allows(&rules, 6, 15, 1, &[]));
        assert!(!allows(&rules, 6, 14, 1, &[]));
        assert!(!allows(&rules, 16, 15, 1, &[]));
    }
}
