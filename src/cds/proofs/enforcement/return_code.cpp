#include "policy_decision.h"
#include "policy_enforcement.h"
#include "modbus_egress.h"

#include <errno.h>
#include <string.h>

extern "C" bool nondet_bool();
extern "C" int nondet_int();

static bool input_claim;
static bool pre_dispatch_claim;
static bool final_claim;
static bool approved;
static bool release_allowed;
static unsigned releases;
static const ModbusOperation *dispatched_operation;
static ModbusReply *endpoint_reply;
static int endpoint_result;
static unsigned claims;
static unsigned decisions;
static unsigned dispatches;

bool proof_claim_succeeds()
{
    ++claims;
    switch (claims)
    {
        case 1: return input_claim;
        case 2: return pre_dispatch_claim;
        case 3: return final_claim;
        default:
            __CPROVER_assert(false, "unexpected fourth buffer claim");
            return false;
    }
}

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *)
{
    ++decisions;
    __CPROVER_assert(claims == 1, "decision follows input claim");
    return approved ? ModbusPolicyDecision::Allow : ModbusPolicyDecision::Deny;
}

ModbusPolicyDecision modbus_policy_release_reply(const ModbusOperation *operation, const ModbusReply *reply)
{
    ++releases;
    __CPROVER_assert(dispatches == 1 && endpoint_result == 0, "only successful dispatch reaches release");
    __CPROVER_assert(operation == dispatched_operation && reply == endpoint_reply,
                     "release sees the dispatched request and its actual reply");
    return release_allowed ? ModbusPolicyDecision::Allow : ModbusPolicyDecision::Deny;
}

int modbus_egress_execute(const ModbusOperation *operation, ModbusReply *reply)
{
    dispatched_operation = operation;
    endpoint_reply = reply;
    reply->values[0] = 4128;
    ++dispatches;
    __CPROVER_assert(claims == 2 && decisions == 1 && approved,
                     "dispatch follows approval and pre-dispatch claim");
    return endpoint_result;
}

int main()
{
    input_claim = nondet_bool();
    pre_dispatch_claim = nondet_bool();
    final_claim = nondet_bool();
    approved = nondet_bool();
    release_allowed = nondet_bool();
    endpoint_result = nondet_int();
    const bool valid_quantity = nondet_bool();

    ModbusOperation input;
    ModbusReply reply;
    memset(&reply, 0xa5, sizeof(reply));
    memset(&input, 0, sizeof(input));
    input.kind = ModbusOperationKind::WriteSingleRegister;
    input.function = 6;
    input.start = 15;
    input.quantity = valid_quantity ? 1 : 2;
    input.values[0] = 4128;

    const int result = modbus_enforce_operation(&input, &reply);
    const bool reached_policy = input_claim && valid_quantity;
    const bool reached_reply_claim = reached_policy && approved;
    const bool dispatched = reached_reply_claim && pre_dispatch_claim;
    const bool reached_release = dispatched && endpoint_result == 0;
    const bool reached_final_claim = reached_release && release_allowed;

    __CPROVER_assert(releases == unsigned(reached_release), "every successful dispatch gets one release decision");
    if (!reached_final_claim || !final_claim)
    {
        unsigned byte = static_cast<unsigned>(nondet_int()) % sizeof(reply);
        __CPROVER_assert(reinterpret_cast<unsigned char *>(&reply)[byte] == 0xa5,
                         "no caller-visible reply bytes change on failure or denial");
    }

    __CPROVER_assert(decisions == unsigned(reached_policy), "decision count matches completed stages");
    __CPROVER_assert(dispatches == unsigned(dispatched), "dispatch count matches completed stages");
    __CPROVER_assert(claims == 1u + unsigned(reached_reply_claim) + unsigned(reached_final_claim),
                     "buffer claims stop at the first failed stage");

    if (!input_claim)
    {
        __CPROVER_assert(result == -EINVAL, "failed input claim returns EINVAL");
    }
    else if (!valid_quantity)
    {
        __CPROVER_assert(result == -EBADMSG, "malformed pump write returns EBADMSG");
    }
    else if (!approved)
    {
        __CPROVER_assert(result == -EACCES, "denial returns EACCES");
    }
    else if (!pre_dispatch_claim)
    {
        __CPROVER_assert(result == -EINVAL, "failed pre-dispatch claim returns EINVAL");
    }
    else if (endpoint_result == -EBADMSG)
    {
        __CPROVER_assert(result == -EPROTO, "malformed endpoint reply maps to EPROTO");
    }
    else if (endpoint_result != 0)
    {
        __CPROVER_assert(result == endpoint_result, "other endpoint errors propagate exactly");
    }
    else if (!release_allowed)
    {
        __CPROVER_assert(result == -EACCES, "release denial returns EACCES");
    }
    else if (!final_claim)
    {
        __CPROVER_assert(result == -EINVAL, "failed final claim returns EINVAL after dispatch");
    }
    else
    {
        __CPROVER_assert(reply.values[0] == 4128, "approved reply reaches the caller");
        __CPROVER_assert(result == 0, "completed pump write returns success");
    }
    return 0;
}
