#include "modbus_egress.h"
#include "policy_enforcement.h"

#include <errno.h>
#include <string.h>

extern "C" bool nondet_bool();
extern "C" uint8_t nondet_u8();
extern "C" uint16_t nondet_u16();

static ModbusReply ot_reply;
static bool values_allowed;
static unsigned release_calls;

bool proof_claim_succeeds()
{
    return true;
}

extern "C" bool modbus_table_allow(uint8_t, uint16_t, uint16_t, const uint16_t *)
{
    return true;
}

int modbus_egress_execute(const ModbusOperation *, ModbusReply *reply)
{
    memcpy(reply, &ot_reply, sizeof(ot_reply));
    return 0;
}

extern "C" bool modbus_table_release_holding(uint16_t start, uint16_t quantity, const uint16_t *values)
{
    ++release_calls;
    __CPROVER_assert(start == ot_reply.start && quantity == ot_reply.quantity,
                     "release evaluator checks the returned register span");
    const unsigned index = nondet_u16() % ModbusReply::MaxReadRegisters;
    __CPROVER_assert(values[index] == ot_reply.values[index],
                     "release evaluator receives the OT values");
    return values_allowed;
}

int main()
{
    ModbusOperation request;
    memset(&request, 0, sizeof(request));
    request.kind = ModbusOperationKind::ReadHoldingRegisters;
    request.function = 3;
    request.start = nondet_u16();
    request.quantity = nondet_u16();
    __CPROVER_assume(request.quantity > 0 && request.quantity <= ModbusReply::MaxReadRegisters);
    __CPROVER_assume(uint32_t(request.start) + request.quantity <= 65536);

    ot_reply.kind = static_cast<ModbusOperationKind>(nondet_u8());
    ot_reply.function = nondet_u8();
    ot_reply.start = nondet_u16();
    ot_reply.quantity = nondet_u16();
    for (unsigned i = 0; i < ModbusReply::MaxReadRegisters; ++i)
    {
        ot_reply.values[i] = nondet_u16();
    }
    values_allowed = nondet_bool();
    const bool matches = ot_reply.kind == request.kind && ot_reply.function == request.function &&
                         ot_reply.start == request.start && ot_reply.quantity == request.quantity;

    ModbusReply caller_reply;
    memset(&caller_reply, 0xa5, sizeof(caller_reply));
    int result = modbus_enforce_operation(&request, &caller_reply);
    __CPROVER_assert(release_calls == unsigned(matches), "only a correlated reply reaches value policy");
    if (matches && values_allowed)
    {
        const unsigned index = nondet_u16() % ModbusReply::MaxReadRegisters;
        __CPROVER_assert(result == 0 && caller_reply.values[index] == ot_reply.values[index],
                         "correlated and approved reply succeeds");
    }
    else
    {
        const unsigned byte = nondet_u16() % sizeof(caller_reply);
        __CPROVER_assert(result == -EACCES, "mismatch or value denial returns EACCES");
        __CPROVER_assert(reinterpret_cast<unsigned char *>(&caller_reply)[byte] == 0xa5,
                         "denial preserves every caller reply byte");
    }
}
