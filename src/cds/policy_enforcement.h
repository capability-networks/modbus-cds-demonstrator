#pragma once

#include "modbus_operation.h"

#include <compartment.h>

/// Check a normalized operation and execute it only when authorized.
/// Only the parser imports this entry point.
int __cheri_compartment("policy_enforcement")
modbus_enforce_operation(const ModbusOperation *operation, ModbusReply *reply);
