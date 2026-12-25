use super::{RULES, allows};

#[kani::proof]
fn occupancy_allows_exactly_one_holding_register_read() {
    let function = kani::any::<u8>();
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();
    let values = kani::any::<[u16; 123]>();

    let decision = allows(RULES, function, start, quantity, &values);
    let expected = function == 3 && start == 0 && quantity == 1;
    assert_eq!(decision, expected);
}
