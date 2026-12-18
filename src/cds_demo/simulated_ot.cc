#include "../cds/modbus_ot_endpoint.h"

#include "../cds/modbus_buffer.hh"

#include <errno.h>
#include <locks.hh>
#include <string.h>

namespace
{
    // The demonstrator uses a simulated unit with holding registers 0 through 15.
    uint16_t registers[] = {
      0x1000, 0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x1007,
      0x1008, 0x1009, 0x100a, 0x100b, 0x100c, 0x100d, 0x100e, 0x100f,
    };
    bool coils[] = {
      true, false, true, false, true, false, true, false,
      true, false, true, false, true, false, true, false,
    };
    static_assert(sizeof(coils) / sizeof(coils[0]) == sizeof(registers) / sizeof(registers[0]));
    FlagLockPriorityInherited registerLock;
}

int modbus_ot_execute(const ModbusOperation *input, ModbusReply *reply)
{
    using CHERI::Permission;
    ModbusOperation operation{};
    if (!modbus_claim_buffer<Permission::Load>(input, sizeof(operation)))
    {
        return -EINVAL;
    }
    memcpy(&operation, input, sizeof(operation));

    constexpr size_t RegisterCount = sizeof(registers) / sizeof(registers[0]);
    switch (operation.kind)
    {
        case ModbusOperationKind::ReadCoils:
        case ModbusOperationKind::ReadDiscreteInputs:
        case ModbusOperationKind::ReadInputRegisters:
        case ModbusOperationKind::ReadHoldingRegisters:
        case ModbusOperationKind::WriteMultipleRegisters:
        case ModbusOperationKind::WriteMultipleCoils:
            break;
        case ModbusOperationKind::WriteSingleCoil:
        case ModbusOperationKind::WriteSingleRegister:
            if (operation.quantity != 1)
            {
                return -EBADMSG;
            }
            break;
        default:
            return -EOPNOTSUPP;
    }
    if (operation.quantity == 0 ||
        size_t(operation.start) + operation.quantity > RegisterCount)
    {
        return -ERANGE;
    }

    ModbusReply result{};
    result.kind = operation.kind;
    result.function = operation.function;
    result.start = operation.start;
    result.quantity = operation.quantity;

    LockGuard guard{registerLock};
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(result)))
    {
        return -EINVAL;
    }

    const auto bytes = operation.quantity * sizeof(uint16_t);
    auto *first = registers + operation.start;
    switch (operation.kind)
    {
        case ModbusOperationKind::ReadHoldingRegisters:
            memcpy(result.values, first, bytes);
            break;
        case ModbusOperationKind::ReadInputRegisters:
            for (size_t i = 0; i < operation.quantity; ++i)
            {
                result.values[i] = 0x2000 + operation.start + i;
            }
            break;
        case ModbusOperationKind::ReadCoils:
        case ModbusOperationKind::ReadDiscreteInputs:
        {
            for (size_t i = 0; i < operation.quantity; ++i)
            {
                const size_t address = operation.start + i;
                const bool value = operation.kind == ModbusOperationKind::ReadCoils
                                     ? coils[address] : (address & 1) != 0;
                result.packed_bits()[i / 8] |= value << (i % 8);
            }
            break;
        }
        case ModbusOperationKind::WriteSingleCoil:
            result.values[0] = operation.values[0];
            [[fallthrough]];
        case ModbusOperationKind::WriteMultipleCoils:
            for (size_t i = 0; i < operation.quantity; ++i)
            {
                coils[operation.start + i] = operation.coil_value(i);
            }
            break;
        case ModbusOperationKind::WriteSingleRegister:
            result.values[0] = operation.values[0];
            [[fallthrough]];
        case ModbusOperationKind::WriteMultipleRegisters:
            memcpy(first, operation.values, bytes);
            break;
        default:
            return -EOPNOTSUPP;
    }

    memcpy(reply, &result, sizeof(result));
    return 0;
}
