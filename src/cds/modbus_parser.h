#pragma once

#include <compartment.h>
#include <stddef.h>
#include <stdint.h>

/// Parse a raw request PDU, then submit its normalized operation to policy.
/// A zero result means policy allowed it. Malformed PDUs are rejected before
/// calling the enforcement compartment.
int __cheri_compartment("modbus_parser")
modbus_parse_and_check(const uint8_t *pdu, size_t length);
