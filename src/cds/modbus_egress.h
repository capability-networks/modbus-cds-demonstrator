#pragma once

#include "modbus_operation.h"

#include <compartment.h>

/// Execute an approved operation against the OT endpoint. Only the policy
/// enforcement compartment imports this entry point.
int __cheri_compartment("modbus_egress")
modbus_egress_execute(const ModbusOperation *operation, ModbusReply *reply);
