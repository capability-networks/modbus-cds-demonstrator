#pragma once

#include "modbus_operation.h"

#include <compartment.h>

enum class ModbusPolicyDecision : int
{
    Deny = 0,
    Allow = 1,
};

/// Evaluate an operation normalized by the parser.
ModbusPolicyDecision __cheri_compartment("policy_decision")
modbus_policy_decide(const ModbusOperation *operation);

#ifdef GATEWAY_POLICY_LEDS
void __cheri_compartment("policy_decision") policy_decision_status();
#endif
