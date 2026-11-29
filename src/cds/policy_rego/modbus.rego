package modbus

import rego.v1

default allow := false

allow if {
    input.function == 3
    input.start >= 0
    input.quantity > 0
    input.start + input.quantity <= 16
}
