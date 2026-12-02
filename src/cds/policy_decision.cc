#include "policy_decision.h"

#ifdef GATEWAY_POLICY_TABLE
extern "C" bool modbus_table_allow(uint8_t function, uint16_t start,
                                   uint16_t quantity, const uint16_t *values);

static_assert(ModbusOperation::MaxWriteRegisters == 123);
static_assert(ModbusOperation::CoilWordBits == 16);

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
	return modbus_table_allow(operation->function, operation->start,
	                          operation->quantity, operation->values)
	         ? ModbusPolicyDecision::Allow
	         : ModbusPolicyDecision::Deny;
}
#elif defined(GATEWAY_READ_ONLY)
ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
	return operation->kind == ModbusOperationKind::ReadHoldingRegisters
	         ? ModbusPolicyDecision::Allow
	         : ModbusPolicyDecision::Deny;
}
#else
ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
	// New coil writes require an explicit TOML rule.
	return operation->kind == ModbusOperationKind::WriteSingleCoil ||
	         operation->kind == ModbusOperationKind::WriteMultipleCoils
	         ? ModbusPolicyDecision::Deny : ModbusPolicyDecision::Allow;
}
#endif
