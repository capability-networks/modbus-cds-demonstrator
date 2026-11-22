#include "policy_decision.h"

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *)
{
	// Demo policy. The PEP only calls this after a successful parse.
	return ModbusPolicyDecision::Allow;
}
