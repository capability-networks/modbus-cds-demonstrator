#pragma once

#include <compartment.h>
#include <stddef.h>
#include <stdint.h>

enum class ModbusOperationKind : uint8_t
{
	ReadHoldingRegisters,
	WriteSingleRegister,
	WriteMultipleRegisters,
	Unclassified,
};

struct ModbusOperation
{
	static constexpr size_t MaxWriteRegisters = 123;

	ModbusOperationKind kind;
	uint8_t function;
	uint16_t start;
	uint16_t quantity;
	uint16_t values[MaxWriteRegisters];
};

/// Parse one raw request PDU, starting at its function byte. Register addresses
/// are zero-based. Functions without a decoder return Unclassified and the
/// function byte, with no executable arguments. Their payload is opaque.
/// Malformed input returns -EBADMSG and invalid capabilities return -EINVAL.
int __cheri_compartment("modbus_parser")
modbus_parse_request(const uint8_t *pdu, size_t length, ModbusOperation *out);
