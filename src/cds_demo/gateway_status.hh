#pragma once
#include <compartment.h>

void __cheri_compartment("gateway_status") enterprise_ipv4_status(bool up);
void __cheri_compartment("gateway_status") ot_ipv4_status(bool up);
void __cheri_compartment("gateway_status") ot_exchange_status(bool success);
void __cheri_compartment("gateway_status") https_listener_status(bool listening);
void __cheri_compartment("gateway_status") gateway_status_run();
