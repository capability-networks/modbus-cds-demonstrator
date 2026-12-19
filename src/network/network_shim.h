#pragma once

#include <NetAPI.h>

/// An opaque connection ID. The shim owns one connection at a time.
typedef int NetworkConnection;
enum { NetworkMaxAdu = 260 };

#ifdef __cplusplus
extern "C" {
#endif

int __cheri_compartment("network_shim")
network_shim_connect(ConnectionCapability peer, Ticks budget);
/// Local TCP port (high 16 bits) and bytes accepted for the send (low 16 bits).
uint32_t __cheri_compartment("network_shim")
network_shim_progress(NetworkConnection connection);
int __cheri_compartment("network_shim")
network_shim_close(NetworkConnection connection, Ticks budget);
int __cheri_compartment("network_shim")
network_shim_send(NetworkConnection connection, const void *data, size_t length,
                  Ticks budget);
int __cheri_compartment("network_shim")
network_shim_receive(NetworkConnection connection, void *data, size_t length,
                     Ticks budget);
int __cheri_compartment("network_shim")
network_shim_flush(NetworkConnection connection);

#ifdef __cplusplus
}
#endif
