#pragma once

#include <NetAPI.h>
#include <modbus.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Create a TCP client for a capability-authorised peer. Call from modbus_shim.
/// Use libmodbus from one application thread. The shim owns one TCP connection.
modbus_t *modbus_new_cheriot_tcp(ConnectionCapability peer);

/// Read the libmodbus error after a failed operation.
int modbus_cheriot_last_error(void);

#ifdef __cplusplus
}
#endif
