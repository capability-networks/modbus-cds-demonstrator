#include "modbus_egress.h"
#include "policy_decision.h"
#include "policy_enforcement.h"

static unsigned decisions;

bool proof_claim_succeeds()
{
    return true;
}

ModbusPolicyDecision modbus_policy_decide(const ModbusOperation *)
{
    ++decisions;
    return ModbusPolicyDecision::Deny;
}

ModbusPolicyDecision modbus_policy_release_reply(const ModbusOperation *, const ModbusReply *)
{
    __CPROVER_assert(false, "denied operation cannot reach reply policy");
    return ModbusPolicyDecision::Deny;
}

int modbus_egress_execute(const ModbusOperation *, ModbusReply *)
{
    __CPROVER_assert(false, "admission alone cannot trigger dispatch");
    return 0;
}

// Describe the canonical representation by function code and by the number
// of low payload bits available to that function. All other bits must be zero.
static bool admissible(const ModbusOperation &op)
{
    ModbusOperationKind kind;
    unsigned max_quantity;
    unsigned bits_per_item = 0;
    switch (op.function)
    {
        case 1:
            kind = ModbusOperationKind::ReadCoils;
            max_quantity = 2000;
            break;
        case 2:
            kind = ModbusOperationKind::ReadDiscreteInputs;
            max_quantity = 2000;
            break;
        case 3:
            kind = ModbusOperationKind::ReadHoldingRegisters;
            max_quantity = 125;
            break;
        case 4:
            kind = ModbusOperationKind::ReadInputRegisters;
            max_quantity = 125;
            break;
        case 5:
            kind = ModbusOperationKind::WriteSingleCoil;
            max_quantity = 1;
            bits_per_item = 1;
            break;
        case 6:
            kind = ModbusOperationKind::WriteSingleRegister;
            max_quantity = 1;
            bits_per_item = 16;
            break;
        case 15:
            kind = ModbusOperationKind::WriteMultipleCoils;
            max_quantity = 1968;
            bits_per_item = 1;
            break;
        case 16:
            kind = ModbusOperationKind::WriteMultipleRegisters;
            max_quantity = 123;
            bits_per_item = 16;
            break;
        default:
            if (op.function == 0 || op.function >= 128 || op.start != 0)
            {
                return false;
            }
            kind = ModbusOperationKind::Unclassified;
            max_quantity = 0;
    }

    if (op.kind != kind || op.quantity > max_quantity ||
        (kind != ModbusOperationKind::Unclassified && op.quantity == 0) ||
        op.quantity > 65536u - op.start)
    {
        return false;
    }

    const unsigned payload_bits = bits_per_item * op.quantity;
    for (unsigned i = 0; i < ModbusOperation::MaxWriteRegisters; ++i)
    {
        const unsigned first_bit = 16 * i;
        if (payload_bits < first_bit + 16)
        {
            const unsigned used = payload_bits > first_bit ? payload_bits - first_bit : 0;
            if (op.values[i] >= (1u << used))
            {
                return false;
            }
        }
    }
    return true;
}

int main()
{
    ModbusOperation input;
    ModbusReply reply;
    __CPROVER_havoc_object(&input);
    const bool expected = admissible(input);
    modbus_enforce_operation(&input, &reply);
    __CPROVER_assert(decisions == (expected ? 1u : 0u),
                     "policy sees exactly the admissible operation shapes");
    return 0;
}
