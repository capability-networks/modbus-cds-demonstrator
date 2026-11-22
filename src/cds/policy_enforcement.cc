#include "policy_enforcement.h"

#include "policy_decision.h"

#include <allocator.h>
#include <cheri.hh>
#include <errno.h>
#include <modbus.h>
#include <string.h>
#include <timeout.h>

namespace
{
	bool valid_shape(const ModbusOperation &operation)
	{
		if (operation.function == 0 || (operation.function & 0x80) != 0 ||
		    uint32_t(operation.start) + operation.quantity > uint32_t{UINT16_MAX} + 1)
		{
			return false;
		}

		size_t valueCount = 0;
		switch (operation.kind)
		{
			case ModbusOperationKind::ReadHoldingRegisters:
				if (operation.function != MODBUS_FC_READ_HOLDING_REGISTERS ||
				    operation.quantity == 0 || operation.quantity > MODBUS_MAX_READ_REGISTERS)
				{
					return false;
				}
				break;
			case ModbusOperationKind::WriteSingleRegister:
				if (operation.function != MODBUS_FC_WRITE_SINGLE_REGISTER ||
				    operation.quantity != 1)
				{
					return false;
				}
				valueCount = 1;
				break;
			case ModbusOperationKind::WriteMultipleRegisters:
				if (operation.function != MODBUS_FC_WRITE_MULTIPLE_REGISTERS ||
				    operation.quantity == 0 ||
				    operation.quantity > ModbusOperation::MaxWriteRegisters)
				{
					return false;
				}
				valueCount = operation.quantity;
				break;
			case ModbusOperationKind::Unclassified:
				if (operation.start != 0 || operation.quantity != 0 ||
				    operation.function == MODBUS_FC_READ_HOLDING_REGISTERS ||
				    operation.function == MODBUS_FC_WRITE_SINGLE_REGISTER ||
				    operation.function == MODBUS_FC_WRITE_MULTIPLE_REGISTERS)
				{
					return false;
				}
				break;
			default:
				return false;
		}

		for (size_t i = valueCount; i < ModbusOperation::MaxWriteRegisters; ++i)
		{
			if (operation.values[i] != 0)
			{
				return false;
			}
		}
		return true;
	}
}

int modbus_policy_check_operation(const ModbusOperation *input)
{
	using namespace CHERI;
	Timeout timeout{0};
	const Capability capability{input};
	ModbusOperation operation{};
	if (heap_claim_ephemeral(&timeout, input) != 0 ||
	    !check_pointer<PermissionSet{Permission::Load}>(input, sizeof(operation)) ||
	    capability.address() < capability.base() ||
	    capability.bounds() < static_cast<ptrdiff_t>(sizeof(operation)))
	{
		return -EINVAL;
	}

	memcpy(&operation, input, sizeof(operation));
	if (!valid_shape(operation))
	{
		return -EBADMSG;
	}
	auto *policyInput = static_cast<const ModbusOperation *>(cheri_permissions_and(
	  cheri_bounds_set(&operation, sizeof(operation)), CHERI_PERM_LOAD));
	return modbus_policy_decide(policyInput) == ModbusPolicyDecision::Allow
	         ? 0
	         : -EACCES;
}
