#![no_main]

use libfuzzer_sys::fuzz_target;

// Compile the same source as the firmware, without the generated policy or C ABI.
#[path = "../../src/evaluator.rs"]
mod evaluator;
use evaluator::{Rule, allows};

const FUNCTIONS: [u8; 8] = [1, 2, 3, 4, 5, 6, 15, 16];

struct Input<'a> {
    bytes: &'a [u8],
    offset: usize,
}

impl Input<'_> {
    fn byte(&mut self) -> u8 {
        let byte = self.bytes.get(self.offset).copied().unwrap_or(0);
        self.offset += 1;
        byte
    }

    fn word(&mut self) -> u16 {
        u16::from_le_bytes([self.byte(), self.byte()])
    }
}

fn rule(input: &mut Input<'_>, function: u8, start: u16) -> Rule {
    let first = start.saturating_sub(input.word());
    let last = start.saturating_add(input.word());
    let width = u32::from(last) - u32::from(first) + 1;
    let limit = match function {
        1 | 2 => 2000,
        3 | 4 => 125,
        5 | 6 => 1,
        15 => 1968,
        16 => 123,
        _ => unreachable!(),
    };
    let max_quantity = (input.word() % limit + 1).min(width.min(u32::from(limit)) as u16);
    let mode = input.byte();
    let values = if function >= 5 && mode & 1 != 0 {
        let a = input.word();
        let b = input.word();
        let (a, b) = if function == 5 || function == 15 {
            (a % 2, b % 2)
        } else {
            (a, b)
        };
        Some((a.min(b), a.max(b)))
    } else {
        None
    };
    Rule {
        function,
        first,
        last,
        max_quantity,
        values,
    }
}

// Independent interval and value calculation. Each rule must cover the full request.
fn reference(rule: Rule, function: u8, start: u16, quantity: u16, values: &[u16]) -> bool {
    if function != rule.function || quantity == 0 || quantity > rule.max_quantity {
        return false;
    }
    if start < rule.first || start > rule.last {
        return false;
    }
    if u32::from(quantity) > u32::from(rule.last) - u32::from(start) + 1 {
        return false;
    }
    if let Some((min, max)) = rule.values {
        for index in 0..usize::from(quantity) {
            let value = if function == 15 {
                values
                    .get(index / 16)
                    .map(|word| (word >> (index % 16)) & 1)
            } else {
                values.get(index).copied()
            };
            if !value.is_some_and(|value| value >= min && value <= max) {
                return false;
            }
        }
    }
    true
}

fuzz_target!(|data: &[u8]| {
    let mut input = Input {
        bytes: data,
        offset: 0,
    };
    let function_index = usize::from(input.byte()) % FUNCTIONS.len();
    let function = FUNCTIONS[function_index];
    let start = input.word();
    let quantity = if input.byte() & 1 == 0 {
        u16::from(input.byte() % 17)
    } else {
        input.word()
    };

    let first = rule(&mut input, function, start);
    let second = rule(&mut input, function, start);
    let other_function =
        FUNCTIONS[(function_index + 1 + usize::from(input.byte()) % 7) % FUNCTIONS.len()];
    let unrelated = rule(&mut input, other_function, start);
    let rules = [first, second];

    let mut values = [0u16; 123];
    for value in &mut values {
        *value = input.word();
    }
    let needed = if function == 15 {
        usize::from(quantity).div_ceil(16)
    } else {
        usize::from(quantity)
    };
    let supplied = if input.byte() & 1 == 0 {
        needed.min(values.len())
    } else {
        usize::from(input.byte()) % (values.len() + 1)
    };
    let values = &values[..supplied];

    let expected = rules
        .iter()
        .copied()
        .any(|rule| reference(rule, function, start, quantity, values));
    assert_eq!(allows(&rules, function, start, quantity, values), expected);
    assert_eq!(
        allows(&[second, first], function, start, quantity, values),
        expected
    );
    assert_eq!(
        allows(
            &[first, second, unrelated],
            function,
            start,
            quantity,
            values
        ),
        expected
    );
    assert!(!allows(&[], function, start, quantity, values));
});
