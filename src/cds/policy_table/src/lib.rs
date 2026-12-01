#![cfg_attr(target_os = "cheriotrtos", no_std)]

struct Rule {
    function: u8,
    first: u16,
    last: u16,
    max_quantity: u16,
}

include!(concat!(env!("OUT_DIR"), "/policy.rs"));

fn allows(rules: &[Rule], function: u8, start: u16, quantity: u16) -> bool {
    if quantity == 0 {
        return false;
    }
    let last = u32::from(start) + u32::from(quantity) - 1;
    rules.iter().any(|rule| {
        function == rule.function
            && start >= rule.first
            && last <= u32::from(rule.last)
            && quantity <= rule.max_quantity
    })
}

#[unsafe(no_mangle)]
extern "C" fn modbus_table_allow(function: u8, start: u16, quantity: u16) -> bool {
    allows(RULES, function, start, quantity)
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
            assert_eq!(allows(&[READ], function, start, quantity), expected);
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
        assert!(allows(&rules, 3, 4, 4));
        assert!(allows(&rules, 3, 8, 8));
        assert!(!allows(&rules, 3, 0, 5));
        assert!(!allows(&rules, 3, 7, 2));
        assert!(!allows(&[], 3, 0, 1));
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
                    allows(core::slice::from_ref(&rule), requested, 4, 1),
                    permitted == requested
                );
            }
        }
    }

    #[test]
    fn writes_require_explicit_rules() {
        let rules = [Rule {
            function: 6,
            first: 15,
            last: 15,
            max_quantity: 1,
        }];
        assert!(allows(&rules, 6, 15, 1));
        assert!(!allows(&rules, 6, 14, 1));
        assert!(!allows(&rules, 16, 15, 1));
    }
}
