#include "../cds/modbus_ot_endpoint.h"

#include "../cds/modbus_buffer.hh"

#include <errno.h>
#include <locks.hh>
#include <string.h>

namespace
{
	// The demonstrator uses a simulated unit with holding registers 0 through 15.
	uint16_t registers[] = {
	  0x1000, 0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x1007,
	  0x1008, 0x1009, 0x100a, 0x100b, 0x100c, 0x100d, 0x100e, 0x100f,
	};
	FlagLockPriorityInherited registerLock;
}

int modbus_ot_execute(const ModbusOperation *input, ModbusReply *reply)
{
	using CHERI::Permission;
	ModbusOperation operation{};
	if (!modbus_claim_buffer<Permission::Load>(input, sizeof(operation)))
	{
		return -EINVAL;
	}
	memcpy(&operation, input, sizeof(operation));

	constexpr size_t RegisterCount = sizeof(registers) / sizeof(registers[0]);
	switch (operation.kind)
	{
		case ModbusOperationKind::ReadHoldingRegisters:
		case ModbusOperationKind::WriteMultipleRegisters:
			break;
		case ModbusOperationKind::WriteSingleRegister:
			if (operation.quantity != 1)
			{
				return -EBADMSG;
			}
			break;
		default:
			return -EOPNOTSUPP;
	}
	if (operation.quantity == 0 ||
	    size_t(operation.start) + operation.quantity > RegisterCount)
	{
		return -ERANGE;
	}

	ModbusReply result{};
	result.kind = operation.kind;
	result.function = operation.function;
	result.start = operation.start;
	result.quantity = operation.quantity;

	LockGuard guard{registerLock};
	if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(result)))
	{
		return -EINVAL;
	}

	const auto bytes = operation.quantity * sizeof(uint16_t);
	auto *first = registers + operation.start;
	if (operation.kind == ModbusOperationKind::ReadHoldingRegisters)
	{
		memcpy(result.values, first, bytes);
	}
	else
	{
		memcpy(first, operation.values, bytes);
		if (operation.kind == ModbusOperationKind::WriteSingleRegister)
		{
			result.values[0] = operation.values[0];
		}
	}

	memcpy(reply, &result, sizeof(result));
	return 0;
}
