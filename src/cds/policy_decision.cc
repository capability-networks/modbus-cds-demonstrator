#include "policy_decision.h"

#ifdef GATEWAY_POLICY_TABLE
extern "C" bool modbus_table_allow(uint8_t function, uint16_t start, uint16_t quantity);

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
	return modbus_table_allow(operation->function, operation->start, operation->quantity)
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
ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *)
{
	// Demo policy. The PEP only calls this after a successful parse.
	return ModbusPolicyDecision::Allow;
}
#endif
