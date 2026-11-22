#pragma once

#include "modbus_operation.h"

#include <compartment.h>

/// Evaluate a normalized operation from the parser. A zero result indicates
/// an explicit allow. Only the parser imports this entry point.
int __cheri_compartment("policy_enforcement")
modbus_policy_check_operation(const ModbusOperation *operation);
