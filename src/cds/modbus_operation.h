#pragma once

#include <stddef.h>
#include <stdint.h>

inline constexpr size_t ModbusMaxPduLength = 253;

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

/// Pointer-free result. Reads return values; writes echo address and count.
struct ModbusReply
{
	static constexpr size_t MaxReadRegisters = 125;

	ModbusOperationKind kind;
	uint8_t function;
	uint16_t start;
	uint16_t quantity;
	uint16_t values[MaxReadRegisters];
};
