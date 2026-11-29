package my_policy

import future.keywords.if

# Combine built-in RTOS checks with custom project rules
default allow := false

allow if {
    data.rtos.valid
}
