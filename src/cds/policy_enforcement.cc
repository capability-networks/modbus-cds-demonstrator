#include "policy_enforcement.h"

#include "modbus_buffer.hh"
#include "modbus_egress.h"
#include "policy_decision.h"

#include <errno.h>
#include <modbus.h>
#include <string.h>

namespace
{
    bool valid_shape(const ModbusOperation &operation)
    {
        if (operation.function == 0 || (operation.function & 0x80) != 0 ||
            uint32_t(operation.start) + operation.quantity > uint32_t{UINT16_MAX} + 1)
        {
            return false;
        }

        size_t valueCount = 0;
        const auto validRead = [&](uint8_t function, uint16_t limit) {
            return operation.function == function && operation.quantity != 0 &&
                   operation.quantity <= limit;
        };
        switch (operation.kind)
        {
            case ModbusOperationKind::ReadCoils:
                if (!validRead(MODBUS_FC_READ_COILS, MODBUS_MAX_READ_BITS))
                {
                    return false;
                }
                break;
            case ModbusOperationKind::ReadDiscreteInputs:
                if (!validRead(MODBUS_FC_READ_DISCRETE_INPUTS, MODBUS_MAX_READ_BITS))
                {
                    return false;
                }
                break;
            case ModbusOperationKind::ReadHoldingRegisters:
                if (!validRead(MODBUS_FC_READ_HOLDING_REGISTERS, MODBUS_MAX_READ_REGISTERS))
                {
                    return false;
                }
                break;
            case ModbusOperationKind::ReadInputRegisters:
                if (!validRead(MODBUS_FC_READ_INPUT_REGISTERS, MODBUS_MAX_READ_REGISTERS))
                {
                    return false;
                }
                break;
            case ModbusOperationKind::WriteSingleCoil:
                if (operation.function != MODBUS_FC_WRITE_SINGLE_COIL ||
                    operation.quantity != 1 || operation.values[0] > 1)
                {
                    return false;
                }
                valueCount = 1;
                break;
            case ModbusOperationKind::WriteMultipleCoils:
            {
                constexpr size_t WordBits = ModbusOperation::CoilWordBits;
                if (operation.function != MODBUS_FC_WRITE_MULTIPLE_COILS ||
                    operation.quantity == 0 || operation.quantity > ModbusOperation::MaxWriteCoils)
                {
                    return false;
                }
                valueCount = (operation.quantity + WordBits - 1) / WordBits;
                const auto usedBits = operation.quantity % WordBits;
                if (usedBits != 0 && (operation.values[valueCount - 1] >> usedBits) != 0)
                {
                    return false;
                }
                break;
            }
            case ModbusOperationKind::WriteSingleRegister:
                if (operation.function != MODBUS_FC_WRITE_SINGLE_REGISTER ||
                    operation.quantity != 1)
                {
                    return false;
                }
                valueCount = 1;
                break;
            case ModbusOperationKind::WriteMultipleRegisters:
                if (operation.function != MODBUS_FC_WRITE_MULTIPLE_REGISTERS ||
                    operation.quantity == 0 ||
                    operation.quantity > ModbusOperation::MaxWriteRegisters)
                {
                    return false;
                }
                valueCount = operation.quantity;
                break;
            case ModbusOperationKind::Unclassified:
                if (operation.start != 0 || operation.quantity != 0 ||
                    operation.function == MODBUS_FC_READ_COILS ||
                    operation.function == MODBUS_FC_READ_DISCRETE_INPUTS ||
                    operation.function == MODBUS_FC_READ_HOLDING_REGISTERS ||
                    operation.function == MODBUS_FC_READ_INPUT_REGISTERS ||
                    operation.function == MODBUS_FC_WRITE_SINGLE_COIL ||
                    operation.function == MODBUS_FC_WRITE_MULTIPLE_COILS ||
                    operation.function == MODBUS_FC_WRITE_SINGLE_REGISTER ||
                    operation.function == MODBUS_FC_WRITE_MULTIPLE_REGISTERS)
                {
                    return false;
                }
                break;
            default:
                return false;
        }

        for (size_t i = valueCount; i < ModbusOperation::MaxWriteRegisters; ++i)
        {
            if (operation.values[i] != 0)
            {
                return false;
            }
        }
        return true;
    }
}

int modbus_enforce_operation(const ModbusOperation *input, ModbusReply *reply)
{
    using namespace CHERI;
    ModbusOperation operation{};
    if (!modbus_claim_buffer<Permission::Load>(input, sizeof(operation)))
    {
        return -EINVAL;
    }

    memcpy(&operation, input, sizeof(operation));
    if (!valid_shape(operation))
    {
        return -EBADMSG;
    }
    auto *policyInput = static_cast<const ModbusOperation *>(cheri_permissions_and(
      cheri_bounds_set(&operation, sizeof(operation)), CHERI_PERM_LOAD));
    if (modbus_policy_decide(policyInput) != ModbusPolicyDecision::Allow)
    {
        return -EACCES;
    }

    ModbusReply response{};
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
    {
        return -EINVAL;
    }
    auto *out = static_cast<ModbusReply *>(cheri_permissions_and(
      cheri_bounds_set(&response, sizeof(response)), CHERI_PERM_STORE));
    int result = modbus_egress_execute(policyInput, out);
    if (result != 0)
    {
        // A malformed reply is an endpoint failure, distinct from a bad PDU.
        return result == -EBADMSG ? -EPROTO : result;
    }
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
    {
        return -EINVAL;
    }
    memcpy(reply, &response, sizeof(response));
    return 0;
}
