#![cfg_attr(not(test), no_std)]

extern crate alloc;

use alloc::collections::BTreeMap;
use regorus::{Engine, Value};

const POLICY: &str = include_str!("../modbus.rego");

fn evaluate(policy: &str, function: u8, start: u16, quantity: u16) -> bool {
    let mut engine = Engine::new();
    if engine
        .add_policy("modbus.rego".into(), policy.into())
        .is_err()
    {
        return false;
    }

    let input = BTreeMap::from([
        (Value::from("function"), Value::from(u32::from(function))),
        (Value::from("start"), Value::from(u32::from(start))),
        (Value::from("quantity"), Value::from(u32::from(quantity))),
    ]);
    engine.set_input(Value::from(input));

    matches!(
        engine.eval_rule("data.modbus.allow".into()),
        Ok(Value::Bool(true))
    )
}

#[unsafe(no_mangle)]
extern "C" fn modbus_rego_allow(function: u8, start: u16, quantity: u16) -> bool {
    evaluate(POLICY, function, start, quantity)
}

#[cfg(not(test))]
mod runtime {
    use core::alloc::{GlobalAlloc, Layout};
    use core::panic::PanicInfo;

    unsafe extern "C" {
        fn modbus_rego_allocate(size: usize, alignment: usize) -> *mut u8;
        fn modbus_rego_free(pointer: *mut u8);
        fn modbus_rego_abort() -> !;
    }

    struct PolicyAllocator;

    unsafe impl GlobalAlloc for PolicyAllocator {
        unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
            unsafe { modbus_rego_allocate(layout.size(), layout.align()) }
        }

        unsafe fn dealloc(&self, pointer: *mut u8, _layout: Layout) {
            unsafe { modbus_rego_free(pointer) }
        }
    }

    #[global_allocator]
    static ALLOCATOR: PolicyAllocator = PolicyAllocator;

    #[panic_handler]
    fn panic(_info: &PanicInfo<'_>) -> ! {
        unsafe { modbus_rego_abort() }
    }
}

#[cfg(test)]
mod tests {
    use super::{evaluate, modbus_rego_allow};

    #[test]
    fn allows_reads_within_the_simulator_range() {
        assert!(modbus_rego_allow(3, 0, 16));
        assert!(modbus_rego_allow(3, 15, 1));
    }

    #[test]
    fn denies_writes_and_reads_outside_the_range() {
        for (function, start, quantity) in [
            (6, 0, 1),
            (16, 0, 2),
            (3, 16, 1),
            (3, 15, 2),
            (3, 0, 0),
            (3, u16::MAX, 1),
        ] {
            assert!(!modbus_rego_allow(function, start, quantity));
        }
    }

    #[test]
    fn denies_invalid_missing_and_non_boolean_rules() {
        for policy in [
            "package",
            "package modbus\nother := true",
            "package modbus\nallow := 1",
        ] {
            assert!(!evaluate(policy, 3, 0, 1));
        }
    }
}
