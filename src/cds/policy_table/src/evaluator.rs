#[derive(Clone, Copy)]
pub(crate) struct Rule {
    pub(crate) function: u8,
    pub(crate) first: u16,
    pub(crate) last: u16,
    pub(crate) max_quantity: u16,
    pub(crate) values: Option<(u16, u16)>,
}

pub(crate) fn allows(
    rules: &[Rule],
    function: u8,
    start: u16,
    quantity: u16,
    values: &[u16],
) -> bool {
    if quantity == 0 {
        return false;
    }
    let last = u32::from(start) + u32::from(quantity) - 1;
    rules
        .iter()
        .any(|rule| rule_matches(rule, function, start, last, quantity, values))
}

pub(crate) fn rule_matches(
    rule: &Rule,
    function: u8,
    start: u16,
    last: u32,
    quantity: u16,
    values: &[u16],
) -> bool {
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
}
