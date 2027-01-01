use super::{RULES, Rule, allows};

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
#[kani::unwind(5)]
fn occupancy_releases_exactly_permitted_holding_values() {
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();
    let values = kani::any::<[u16; 125]>();

    let expected = match (start, quantity) {
        (0, 1) => values[0] <= 1,
        (1, 1) => values[0] <= 1000,
        (0, 2) => values[0] <= 1 && values[1] <= 1000,
        _ => false,
    };
    // The FFI entry point expects a live array of 125 register values.
    let released = unsafe { super::modbus_table_release_holding(start, quantity, &values) };
    assert_eq!(released, expected);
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

fn arbitrary_register_rule(function: u8, limit: u16) -> Rule {
    let first = kani::any::<u16>();
    let last = kani::any::<u16>();
    let max_quantity = kani::any::<u16>();
    kani::assume(first <= last);
    kani::assume((1..=limit).contains(&max_quantity));
    kani::assume(u32::from(max_quantity) <= u32::from(last) - u32::from(first) + 1);

    Rule {
        function,
        first,
        last,
        max_quantity,
        values: None,
    }
}

fn covers_register_span(rule: &Rule, start: u16, quantity: u16) -> bool {
    start >= rule.first
        && start <= rule.last
        && quantity > 0
        && quantity <= rule.max_quantity
        && u32::from(quantity) <= u32::from(rule.last) - u32::from(start) + 1
}

#[kani::proof]
#[kani::unwind(4)]
fn two_read_rules_allow_exactly_the_reads_one_rule_covers() {
    let rules = [
        arbitrary_register_rule(3, 125),
        arbitrary_register_rule(3, 125),
    ];
    let function = kani::any::<u8>();
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();

    let expected = function == 3
        && (covers_register_span(&rules[0], start, quantity)
            || covers_register_span(&rules[1], start, quantity));
    assert_eq!(allows(&rules, function, start, quantity, &[]), expected);
}

#[kani::proof]
#[kani::unwind(4)]
fn two_write_rules_require_one_range_to_cover_both_values() {
    let start = kani::any::<u16>();
    kani::assume(start < u16::MAX);
    let ranges = kani::any::<[(u16, u16); 2]>();
    let rules = ranges.map(|(min, max)| {
        kani::assume(min <= max);
        Rule {
            function: 16,
            first: start,
            last: start + 1,
            max_quantity: 2,
            values: Some((min, max)),
        }
    });

    let values = kani::any::<[u16; 2]>();
    let lowest = values[0].min(values[1]);
    let highest = values[0].max(values[1]);
    let expected = ranges
        .iter()
        .any(|&(min, max)| min <= lowest && highest <= max);
    assert_eq!(allows(&rules, 16, start, 2, &values), expected);
}

#[kani::proof]
#[kani::unwind(18)]
fn packed_coil_write_checks_all_17_requested_bits() {
    let required_bit = u16::from(kani::any::<bool>());
    let rule = Rule {
        function: 15,
        first: 0,
        last: 16,
        max_quantity: 17,
        values: Some((required_bit, required_bit)),
    };
    let words = kani::any::<[u16; 2]>();

    // The first word holds 16 coils. Only bit zero of the second word is requested.
    let required_word = if required_bit == 1 { u16::MAX } else { 0 };
    let expected = words[0] == required_word && (words[1] & 1) == required_bit;
    assert_eq!(allows(&[rule], 15, 0, 17, &words), expected);
}

#[kani::proof]
#[kani::unwind(33)]
fn packed_coil_writes_up_to_32_match_the_requested_bits() {
    let mut rule = arbitrary_register_rule(15, 32);
    rule.values = kani::any::<Option<(u16, u16)>>();
    if let Some((min, max)) = rule.values {
        kani::assume(min <= max && max <= 1);
    }

    let function = kani::any();
    let start = kani::any();
    let quantity = kani::any();
    let words = kani::any::<[u16; 123]>();
    let expected = function == 15
        && covers_register_span(&rule, start, quantity)
        && rule.values.is_none_or(|(min, max)| {
            // Coil zero is the low bit of the first word. Widen so a
            // 32-coil request can form its mask without shift overflow.
            let packed = u64::from(words[0]) | (u64::from(words[1]) << 16);
            let mask = (1u64 << quantity) - 1;
            let requested_bits = packed & mask;
            (min == 0 || requested_bits == mask) && (max == 1 || requested_bits == 0)
        });
    assert_eq!(allows(&[rule], function, start, quantity, &words), expected);
}

#[kani::proof]
#[kani::unwind(124)]
fn single_multiple_register_write_rule_matches_its_specification() {
    let mut rule = arbitrary_register_rule(16, 123);
    rule.values = kani::any::<Option<(u16, u16)>>();
    if let Some((min, max)) = rule.values {
        kani::assume(min <= max);
    }

    let function = kani::any::<u8>();
    let start = kani::any::<u16>();
    let quantity = kani::any::<u16>();
    let values = kani::any::<[u16; 123]>();

    let expected = function == 16
        && covers_register_span(&rule, start, quantity)
        && rule.values.is_none_or(|(min, max)| {
            (0..values.len())
                .all(|i| i >= usize::from(quantity) || (min <= values[i] && values[i] <= max))
        });
    assert_eq!(
        allows(&[rule], function, start, quantity, &values),
        expected
    );
}

#[kani::proof]
fn empty_table_denies_every_request() {
    let values = kani::any::<[u16; 123]>();
    assert!(!allows(&[], kani::any(), kani::any(), kani::any(), &values));
}

// For a fixed request, each rule has a single match outcome. Encode an
// independent outcome for each position to exercise every possible pattern.
fn symbolic_match_outcome(
    rule: &Rule,
    _function: u8,
    _start: u16,
    _last: u32,
    _quantity: u16,
    _values: &[u16],
) -> bool {
    rule.first != 0
}

#[kani::proof]
#[kani::stub(super::evaluator::rule_matches, symbolic_match_outcome)]
#[kani::unwind(65)]
fn extending_table_allows_exactly_prior_or_new_match() {
    let outcomes = kani::any::<u64>();
    let rules: [Rule; 64] = core::array::from_fn(|index| Rule {
        function: 3,
        first: ((outcomes >> index) & 1) as u16,
        last: 15,
        max_quantity: 1,
        values: None,
    });
    let previous_len = usize::from(kani::any::<u8>());
    kani::assume(previous_len < rules.len());

    let function = kani::any();
    let start = kani::any();
    let quantity = kani::any();
    let values = kani::any::<[u16; 123]>();
    let before = allows(&rules[..previous_len], function, start, quantity, &values);
    let after = allows(&rules[..=previous_len], function, start, quantity, &values);
    let new_match = quantity != 0 && ((outcomes >> previous_len) & 1) != 0;
    assert_eq!(after, before || new_match);
}

#[kani::proof]
#[kani::unwind(3)]
fn single_read_rule_matches_only_its_address_space_and_span() {
    let read_function = kani::any::<u8>();
    kani::assume((1..=4).contains(&read_function));
    let limit = if read_function <= 2 { 2000 } else { 125 };
    let rule = arbitrary_register_rule(read_function, limit);

    let function = kani::any();
    let start = kani::any();
    let quantity = kani::any();
    let values = kani::any::<[u16; 123]>();
    let expected = function == read_function && covers_register_span(&rule, start, quantity);
    assert_eq!(
        allows(&[rule], function, start, quantity, &values),
        expected
    );
}

fn check_single_write_rule(write_function: u8, value_limit: u16) {
    let mut rule = arbitrary_register_rule(write_function, 1);
    rule.values = kani::any::<Option<(u16, u16)>>();
    if let Some((min, max)) = rule.values {
        kani::assume(min <= max && max <= value_limit);
    }

    let function = kani::any();
    let start = kani::any();
    let quantity = kani::any();
    let values = kani::any::<[u16; 123]>();
    kani::assume(values[0] <= value_limit);

    let expected = function == write_function
        && quantity == 1
        && (rule.first..=rule.last).contains(&start)
        && rule
            .values
            .is_none_or(|(min, max)| (min..=max).contains(&values[0]));
    assert_eq!(
        allows(&[rule], function, start, quantity, &values),
        expected
    );
}

#[kani::proof]
#[kani::unwind(3)]
fn single_coil_write_rule_matches_its_specification() {
    // The enforcement point checks that a single coil value is zero or one.
    check_single_write_rule(5, 1);
}

#[kani::proof]
#[kani::unwind(3)]
fn single_register_write_rule_matches_its_specification() {
    check_single_write_rule(6, u16::MAX);
}
