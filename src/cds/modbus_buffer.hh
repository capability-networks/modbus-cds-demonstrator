#pragma once

#include <allocator.h>
#include <cheri.hh>
#include <timeout.h>

/// Claim a caller buffer for an immediate local copy. Claim again after any
/// cross-compartment call before reading or writing through the pointer.
template<CHERI::Permission Permission, typename T>
bool modbus_claim_buffer(T *pointer, size_t size)
{
    using namespace CHERI;
    Timeout timeout{0};
    const Capability capability{pointer};
    return heap_claim_ephemeral(&timeout, pointer) == 0 &&
           check_pointer<PermissionSet{Permission}>(pointer, size) &&
           capability.address() >= capability.base() &&
           capability.bounds() >= static_cast<ptrdiff_t>(size);
}
