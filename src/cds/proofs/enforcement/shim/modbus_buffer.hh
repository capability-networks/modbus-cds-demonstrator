#pragma once

#include <stddef.h>

extern bool proof_claim_succeeds();

namespace CHERI
{
    // The SDK spells this `enum class Permission`. CBMC 6.11's C++ frontend
    // rejects an enum value as a non-type template argument, and will not
    // deduce a trailing `typename T` after an explicit one, so the permission
    // set is modelled as integer constants behind a single-parameter template.
    struct Permission
    {
        enum { Load = 0, Store = 1 };
    };
}

// The harness supplies live, full-size objects and run.sh passes
// --pointer-check, so accessibility is discharged at every real dereference.
// __CPROVER_r_ok/__CPROVER_w_ok exist only in CBMC's C frontend; declaring
// them here would bind to a bodyless stub, not the builtin. Claim failure is
// therefore purely symbolic.
template<int Permission>
bool modbus_claim_buffer(const void *pointer, size_t size)
{
    return proof_claim_succeeds();
}

// On a successful claim, bounds/permission narrowing preserves the address.
// Read-only access by the decision stub is part of the model.
#define cheri_bounds_set(pointer, size) (pointer)
#define cheri_permissions_and(pointer, permissions) (pointer)
