#pragma once
#include "../modbus/ot_trace.hh"
#include <compartment.h>
#include <stdint.h>

void __cheri_compartment("gateway_log") log_enterprise_ipv4(bool up);
void __cheri_compartment("gateway_log") log_ot_ipv4(bool up);
void __cheri_compartment("gateway_log") log_listener(bool open);
void __cheri_compartment("gateway_log") log_policy(uint32_t request, uint8_t function,
                                                  uint16_t address, uint16_t count, bool allowed);
void __cheri_compartment("gateway_log") log_ot_result(uint32_t request, int result, uint32_t elapsedMs,
                                                      OtStage stage, OtWireIds wire, OtByteCounts bytes);
void __cheri_compartment("gateway_log") log_http_response(uint32_t request, unsigned status);
void __cheri_compartment("gateway_log") gateway_log_banner();
void __cheri_compartment("gateway_log") gateway_log_run();
