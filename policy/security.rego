package cds_demo

# Combine built-in RTOS checks with custom project rules
default allow := false

allow {
    data.rtos.valid
}
