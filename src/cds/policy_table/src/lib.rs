#![cfg_attr(target_os = "cheriotrtos", no_std)]

struct Rule {
    function: u8,
    first: u16,
    last: u16,
    max_quantity: u16,
    values: Option<(u16, u16)>,
}

include!(concat!(env!("OUT_DIR"), "/policy.rs"));

fn allows(rules: &[Rule], function: u8, start: u16, quantity: u16, values: &[u16]) -> bool {
    if quantity == 0 {
        return false;
    }
    let last = u32::from(start) + u32::from(quantity) - 1;
    rules.iter().any(|rule| {
        function == rule.function
            && start >= rule.first
            && last <= u32::from(rule.last)
            && quantity <= rule.max_quantity
            && rule.values.is_none_or(|(min, max)| {
                (0..usize::from(quantity)).all(|index| {
                    let value = if function == 15 {
                        values
                            .get(index / 16)
                            .map(|word| (word >> (index % 16)) & 1)
                    } else {
                        values.get(index).copied()
                    };
                    value.is_some_and(|value| (min..=max).contains(&value))
                })
            })
    })
}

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
