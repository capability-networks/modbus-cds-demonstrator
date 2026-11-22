#include "modbus_parser.h"

#include <allocator.h>
#include <cheri.hh>
#include <errno.h>
#include <modbus-private.h>
#include <string.h>
#include <timeout.h>

int modbus_cheriot_errno;

// libmodbus only calls this with link error recovery enabled. The parser's
// in-memory context leaves recovery disabled.
void modbus_cheriot_sleep(uint32_t, uint32_t) {}

namespace
{
	constexpr size_t WriteDataOffset = 1 + 2 + 2 + 1;
	static_assert(ModbusOperation::MaxWriteRegisters == MODBUS_MAX_WRITE_REGISTERS);

	struct Input
	{
		const uint8_t *next;
		size_t remaining;
	};

	ssize_t read_bytes(modbus_t *ctx, uint8_t *out, int requested,
	                   const timeval *, int, int)
	{
		auto &input = *static_cast<Input *>(ctx->backend_data);
		if (input.remaining < static_cast<size_t>(requested))
		{
			return -1;
		}
		memcpy(out, input.next, requested);
		input.next += requested;
		input.remaining -= requested;
		return requested;
	}

	int check_complete(modbus_t *ctx, uint8_t *, int length)
	{
		auto &input = *static_cast<Input *>(ctx->backend_data);
		return input.remaining == 0 ? length : -1;
	}

	const modbus_backend_t backend{
	  .header_length = 0,
	  .checksum_length = 0,
	  .max_adu_length = MODBUS_MAX_PDU_LENGTH,
	  .recv_timed = read_bytes,
	  .check_integrity = check_complete,
	  .is_connected = [](modbus_t *) -> unsigned { return 1; },
	};

	uint16_t read_u16(const uint8_t *bytes)
	{
		return (uint16_t(bytes[0]) << 8) | bytes[1];
	}
	ModbusOperationKind classify(uint8_t function)
	{
		switch (function)
		{
			case MODBUS_FC_READ_HOLDING_REGISTERS:
				return ModbusOperationKind::ReadHoldingRegisters;
			case MODBUS_FC_WRITE_SINGLE_REGISTER:
				return ModbusOperationKind::WriteSingleRegister;
			case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
				return ModbusOperationKind::WriteMultipleRegisters;
			default:
				return ModbusOperationKind::Unclassified;
		}
	}

	bool decode_register_operation(Input &input, ModbusOperation &request)
	{
		modbus_t ctx{};
		ctx.backend = &backend;
		ctx.backend_data = &input;
		uint8_t parsed[MODBUS_MAX_PDU_LENGTH];
		if (_modbus_receive_msg(&ctx, parsed, MSG_INDICATION) < 0)
		{
			return false;
		}

		request.start = read_u16(parsed + 1);
		if (request.kind == ModbusOperationKind::WriteSingleRegister)
		{
			request.quantity = 1;
			request.values[0] = read_u16(parsed + 3);
			return true;
		}

		request.quantity = read_u16(parsed + 3);
		bool isRead = request.kind == ModbusOperationKind::ReadHoldingRegisters;
		const uint16_t limit = isRead ? MODBUS_MAX_READ_REGISTERS : MODBUS_MAX_WRITE_REGISTERS;
		if (request.quantity == 0 || request.quantity > limit ||
		    uint32_t(request.start) + request.quantity > uint32_t{UINT16_MAX} + 1)
		{
			return false;
		}
		if (!isRead)
		{
			if (parsed[WriteDataOffset - 1] != 2 * request.quantity)
			{
				return false;
			}
			for (size_t i = 0; i < request.quantity; ++i)
			{
				request.values[i] = read_u16(parsed + WriteDataOffset + 2 * i);
			}
		}
		return true;
	}
}

int modbus_parse_request(const uint8_t *pdu, size_t length, ModbusOperation *out)
{
	using namespace CHERI;
	if (length == 0 || length > MODBUS_MAX_PDU_LENGTH)
	{
		return -EBADMSG;
	}

	Timeout timeout{0};
	const Capability inputCapability{pdu};
	if (heap_claim_ephemeral(&timeout, pdu) != 0 ||
	    !check_pointer<PermissionSet{Permission::Load}>(pdu, length) ||
	    inputCapability.address() < inputCapability.base() ||
	    inputCapability.bounds() < static_cast<ptrdiff_t>(length))
	{
		return -EINVAL;
	}

	uint8_t snapshot[MODBUS_MAX_PDU_LENGTH];
	memcpy(snapshot, pdu, length);
	ModbusOperation request{};
	request.function = snapshot[0];
	if (request.function == 0 || (request.function & 0x80) != 0)
	{
		return -EBADMSG;
	}
	request.kind = classify(request.function);
	Input input{snapshot, length};
	if (request.kind != ModbusOperationKind::Unclassified &&
	    !decode_register_operation(input, request))
	{
		return -EBADMSG;
	}

	const Capability outputCapability{out};
	if (heap_claim_ephemeral(&timeout, out) != 0 ||
	    !check_pointer<PermissionSet{Permission::Store}>(out, sizeof(request)) ||
	    outputCapability.address() < outputCapability.base() ||
	    outputCapability.bounds() < static_cast<ptrdiff_t>(sizeof(request)))
	{
		return -EINVAL;
	}
	memcpy(out, &request, sizeof(request));
	return 0;
}
