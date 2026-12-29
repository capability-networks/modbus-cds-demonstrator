#include "policy_decision.h"
#include "policy_enforcement.h"
#include "modbus_egress.h"

#include <string.h>

extern "C" bool nondet_bool();
extern "C" int nondet_int();
static bool pump_case;
static bool approved;
static bool pre_dispatch_claim_seen;
static bool pre_dispatch_claim_ok;
static unsigned decision_calls;
static unsigned egress_calls;
static ModbusOperation submitted;
static ModbusOperation reviewed;
static ModbusOperation *caller_input;

static bool same_fields(const ModbusOperation &a, const ModbusOperation &b)
{
    return a.requestId == b.requestId && a.kind == b.kind && a.function == b.function &&
           a.start == b.start && a.quantity == b.quantity;
}

bool proof_claim_succeeds()
{
    const bool ok = pump_case || nondet_bool();
    if (decision_calls != 0 && egress_calls == 0)
    {
        __CPROVER_assert(!pre_dispatch_claim_seen, "only one claim between decision and egress");
        pre_dispatch_claim_seen = true;
        pre_dispatch_claim_ok = ok;
    }
    return ok;
}

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *op)
{
    ++decision_calls;
    __CPROVER_assert(same_fields(*op, submitted), "decision preserves submitted operation fields");
    for (size_t i = 0; i < ModbusOperation::MaxWriteRegisters; ++i)
    {
        __CPROVER_assert(op->values[i] == submitted.values[i], "decision preserves submitted payload");
    }
    memcpy(&reviewed, op, sizeof(reviewed));
    approved = nondet_bool();

    // A caller may change its own buffer after the decision. The snapshot
    // used for dispatch must survive even that change.
    __CPROVER_havoc_object(caller_input);
    return approved ? ModbusPolicyDecision::Allow : ModbusPolicyDecision::Deny;
}

ModbusPolicyDecision modbus_policy_release_reply(const ModbusOperation *, const ModbusReply *)
{
    return ModbusPolicyDecision::Allow;
}

int modbus_egress_execute(const ModbusOperation *op, ModbusReply *)
{
    ++egress_calls;
    __CPROVER_assert(decision_calls == 1 && approved, "dispatch requires prior approval");
    __CPROVER_assert(pre_dispatch_claim_ok, "dispatch follows a successful reply claim");
    __CPROVER_assert(egress_calls == 1, "at most one dispatch per invocation");
    __CPROVER_assert(same_fields(*op, reviewed), "dispatch preserves operation fields");
    for (size_t i = 0; i < ModbusOperation::MaxWriteRegisters; ++i)
    {
        __CPROVER_assert(op->values[i] == reviewed.values[i], "dispatch preserves payload");
    }
    return nondet_int();
}

int main()
{
    ModbusOperation input;
    ModbusReply reply;
    caller_input = &input;
    pump_case = nondet_bool();
    if (pump_case)
    {
        memset(&input, 0, sizeof(input));
        input.kind = ModbusOperationKind::WriteSingleRegister;
        input.function = 6;
        input.start = 15;
        input.quantity = 1;
        input.values[0] = 4128;
    }
    else
    {
        __CPROVER_havoc_object(&input);
    }
    memcpy(&submitted, &input, sizeof(submitted));
    modbus_enforce_operation(&input, &reply);
    __CPROVER_assert(pre_dispatch_claim_seen == approved, "every approval reaches the reply claim");
    __CPROVER_assert(egress_calls == (approved && pre_dispatch_claim_ok ? 1u : 0u),
                     "approved operation dispatches exactly when the reply claim succeeds");
    if (pump_case)
    {
        __CPROVER_assert(decision_calls == 1, "valid pump write reaches policy");
        __CPROVER_assert(egress_calls == (approved ? 1u : 0u),
                         "valid pump write dispatches exactly when approved");
    }
    return 0;
}
