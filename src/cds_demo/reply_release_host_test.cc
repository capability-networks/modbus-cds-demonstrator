// Exercise the compiled policy and production return path with a synthetic OT reply.
#include "modbus_ot_endpoint.h"
#include "policy_enforcement.h"
#include <cassert>
#include <cerrno>
#include <cstring>

static uint16_t otValues[2];
static int otError;

bool proof_claim_succeeds()
{
    return true;
}

int modbus_ot_execute(const ModbusOperation *operation, ModbusReply *reply)
{
    reply->kind = operation->kind;
    reply->function = operation->function;
    reply->start = operation->start;
    reply->quantity = operation->quantity;
    for (unsigned i = 0; i < operation->quantity; ++i)
    {
        reply->values[i] = otValues[operation->start + i];
    }
    return otError;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const bool occupancy = std::strcmp(argv[1], "occupancy") == 0;
    ModbusOperation op{};
    op.kind = ModbusOperationKind::ReadHoldingRegisters;
    op.function = 3;
    auto check = [&](unsigned start, unsigned quantity, int expected) {
        op.start = start;
        op.quantity = quantity;
        ModbusReply reply;
        std::memset(&reply, 0xa5, sizeof(reply));
        auto result = modbus_enforce_operation(&op, &reply);
        assert(result == expected);
        if (result == 0)
        {
            assert(reply.quantity == quantity);
            for (unsigned i = 0; i < quantity; ++i)
            {
                assert(reply.values[i] == otValues[start + i]);
            }
        }
        else
        {
            unsigned char sentinel[sizeof(reply)];
            std::memset(sentinel, 0xa5, sizeof(sentinel));
            assert(std::memcmp(&reply, sentinel, sizeof(reply)) == 0);
        }
    };

    otValues[1] = 600;
    for (uint16_t occupied = 0; occupied <= 1; ++occupied)
    {
        otValues[0] = occupied;
        check(0, 1, 0);
        check(0, 2, 0);
    }
    otValues[0] = 7;
    check(0, 1, occupancy ? -EACCES : 0);
    check(0, 2, occupancy ? -EACCES : 0);
    otValues[0] = 1;
    otValues[1] = 1000;
    check(1, 1, 0);
    otValues[1] = 1001;
    check(1, 1, occupancy ? -EACCES : 0);
    check(0, 2, occupancy ? -EACCES : 0);
    otError = -ETIMEDOUT;
    check(0, 2, -ETIMEDOUT);
    if (occupancy)
    {
        otError = 0;
        op.kind = ModbusOperationKind::WriteSingleRegister;
        op.function = 6;
        op.values[0] = otValues[1] = 750;
        check(1, 1, 0);
    }
}
