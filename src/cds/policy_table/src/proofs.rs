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
