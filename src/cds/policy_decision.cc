#include "policy_decision.h"

#ifdef GATEWAY_READ_ONLY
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
