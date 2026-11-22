#pragma once

#include "modbus_operation.h"

#include <compartment.h>

/// Typed interface implemented by the OT endpoint selected by the firmware.
int __cheri_compartment(MODBUS_OT_ENDPOINT_COMPARTMENT)
modbus_ot_execute(const ModbusOperation *operation, ModbusReply *reply);
