#include "policy_decision.h"

#ifdef GATEWAY_REGORUS
#	include <stdlib.h>

namespace
{
	// Bound the probe's allocation authority independently of the network stack.
	DECLARE_AND_DEFINE_ALLOCATOR_CAPABILITY(policyHeap, 16 * 1024);
}

extern "C" bool modbus_rego_allow(uint8_t function, uint16_t start, uint16_t quantity);

extern "C" void *modbus_rego_allocate(size_t size, size_t alignment)
{
	// Reserve space for the original heap capability before the aligned result.
	// Rust supplies a nonzero power-of-two alignment through GlobalAlloc.
	if (alignment < alignof(void *))
	{
		alignment = alignof(void *);
	}
	const size_t overhead = sizeof(void *) + alignment - 1;
	if (size > SIZE_MAX - overhead)
	{
		return nullptr;
	}

	Timeout timeout{0};
	auto *allocation = static_cast<char *>(heap_allocate(
	  &timeout, STATIC_SEALED_VALUE(policyHeap), size + overhead));
	if (!__builtin_cheri_tag_get(allocation))
	{
		return nullptr;
	}
	auto *result = __builtin_align_up(allocation + sizeof(void *), alignment);
	reinterpret_cast<void **>(result)[-1] = allocation;
	return result;
}

extern "C" void modbus_rego_free(void *pointer)
{
	auto *allocation = reinterpret_cast<void **>(pointer)[-1];
	if (heap_free(STATIC_SEALED_VALUE(policyHeap), allocation) != 0)
	{
		abort();
	}
}

extern "C" [[noreturn]] void modbus_rego_abort()
{
	abort();
}

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *operation)
{
	return modbus_rego_allow(operation->function, operation->start, operation->quantity)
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
