#pragma once

#include <stddef.h>
#include <stdint.h>

inline constexpr size_t ModbusMaxPduLength = 253;

enum class ModbusOperationKind : uint8_t
{
	ReadHoldingRegisters,
	ReadInputRegisters,
	ReadCoils,
	ReadDiscreteInputs,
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

/// Pointer-free result. Reads return values; writes echo address and count.
struct ModbusReply
{
	static constexpr size_t MaxReadRegisters = 125;
	static constexpr size_t MaxReadBits = 8 * sizeof(uint16_t) * MaxReadRegisters;

	ModbusOperationKind kind;
	uint8_t function;
	uint16_t start;
	uint16_t quantity;
	uint16_t values[MaxReadRegisters];

	// Bit reads use the same storage as register reads, in Modbus wire order.
	uint8_t *packed_bits()
	{
		return reinterpret_cast<uint8_t *>(values);
	}

	const uint8_t *packed_bits() const
	{
		return reinterpret_cast<const uint8_t *>(values);
	}
};
