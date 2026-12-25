use super::{RULES, allows};

#[kani::proof]
#[kani::unwind(5)]
fn occupancy_allows_only_defined_reads_and_confidence_writes() {
    let function = kani::any::<u8>();
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();
    let values = kani::any::<[u16; 123]>();

    let decision = allows(RULES, function, start, quantity, &values);
    let permitted_read = function == 3 && matches!((start, quantity), (0, 1) | (0, 2) | (1, 1));
    let permitted_write = function == 6 && start == 1 && quantity == 1 && values[0] <= 1000;
    assert_eq!(decision, permitted_read || permitted_write);
}

#[kani::proof]
#[kani::unwind(8)]
fn pump_allows_only_controlled_modbus_operations() {
    let function = kani::any::<u8>();
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();
    let values = kani::any::<[u16; 123]>();

    let valid_setpoint = |value: u16| (4096..=4351).contains(&value);
    let expected = match function {
        // Every requested coil or holding register must lie in 0..=15.
        1 | 3 => quantity > 0 && u32::from(start) + u32::from(quantity) <= 16,
        5 => start == 0 && quantity == 1 && values[0] == 0,
        6 => start == 15 && quantity == 1 && valid_setpoint(values[0]),
        // FC15 packs coil values least-significant bit first.
        15 => match (start, quantity) {
            (8 | 9, 1) => values[0] & 1 == 1,
            (8, 2) => values[0] & 3 == 3,
            _ => false,
        },
        16 => match (start, quantity) {
            (12 | 13, 1) => valid_setpoint(values[0]),
            (12, 2) => valid_setpoint(values[0]) && valid_setpoint(values[1]),
            _ => false,
        },
        _ => false,
    };

    assert_eq!(allows(RULES, function, start, quantity, &values), expected);
}
