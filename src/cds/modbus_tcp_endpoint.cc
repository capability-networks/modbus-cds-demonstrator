#include "modbus_ot_endpoint.h"

#include "modbus_buffer.hh"
#include "../modbus/modbus_shim.h"

#include <errno.h>
#include <locks.hh>
#include <string.h>

namespace
{
	constexpr int Unit = GATEWAY_OT_UNIT;
	static_assert(Unit >= 1 && Unit <= 247);
	DECLARE_AND_DEFINE_CONNECTION_CAPABILITY(otPeer, GATEWAY_OT_HOST, 502, ConnectionTypeTCP);

	// The current libmodbus shim owns one connection and one errno slot.
	FlagLockPriorityInherited transactionLock;

	int last_error()
	{
		int error = modbus_cheriot_last_error();
		return error > 0 ? -error : -EIO;
	}

	int transact(const ModbusOperation &operation, ModbusReply &response)
	{
		modbus_t *ctx = modbus_new_cheriot_tcp(CONNECTION_CAPABILITY(otPeer));
		if (ctx == nullptr)
		{
			return last_error();
		}

		int rc = modbus_set_slave(ctx, Unit);
		if (rc == 0)
		{
			rc = modbus_connect(ctx);
		}
		if (rc == 0)
		{
			switch (operation.kind)
			{
				case ModbusOperationKind::ReadHoldingRegisters:
					rc = modbus_read_registers(ctx, operation.start, operation.quantity,
					                           response.values);
					break;
				case ModbusOperationKind::WriteSingleRegister:
					rc = modbus_write_register(ctx, operation.start, operation.values[0]);
					break;
				case ModbusOperationKind::WriteMultipleRegisters:
					rc = modbus_write_registers(ctx, operation.start, operation.quantity,
					                            operation.values);
					break;
				default:
					break;
			}
		}

		int result = rc < 0 ? last_error() : (rc == operation.quantity ? 0 : -EBADMSG);
		modbus_free(ctx);
		return result;
	}
}

int modbus_ot_execute(const ModbusOperation *input, ModbusReply *reply)
{
	using CHERI::Permission;
	ModbusOperation operation{};
	ModbusReply response{};
	if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)) ||
	    !modbus_claim_buffer<Permission::Load>(input, sizeof(operation)))
	{
		return -EINVAL;
	}

	memcpy(&operation, input, sizeof(operation));
	if (operation.kind == ModbusOperationKind::Unclassified)
	{
		return -EOPNOTSUPP;
	}

	response.kind = operation.kind;
	response.function = operation.function;
	response.start = operation.start;
	response.quantity = operation.quantity;
	if (operation.kind == ModbusOperationKind::WriteSingleRegister)
	{
		response.values[0] = operation.values[0];
	}

	LockGuard guard{transactionLock};
	int result = transact(operation, response);
	if (result != 0)
	{
		return result;
	}
	if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
	{
		return -EINVAL;
	}
	memcpy(reply, &response, sizeof(response));
	return 0;
}
