#pragma once

#include "modbus_operation.h"

#include <compartment.h>
#include <stddef.h>
#include <stdint.h>

/// Parse a raw request PDU and submit it for policy-controlled execution.
/// A zero result returns a decoded response in reply. Malformed PDUs are
/// rejected before calling the enforcement compartment.
int __cheri_compartment("modbus_parser")
modbus_parse_and_execute(const uint8_t *pdu, size_t length, ModbusReply *reply, uint32_t requestId = 0);
