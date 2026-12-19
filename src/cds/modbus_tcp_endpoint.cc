#include "modbus_ot_endpoint.h"
#ifdef GATEWAY_EVENT_LOG
#    include "../cds_demo/gateway_log.hh"
#    include <thread.h>
#endif

#ifdef GATEWAY_OT_REPLY_LED
#    include "../cds_demo/gateway_status.hh"
#endif
#include "modbus_buffer.hh"
#include "../modbus/modbus_shim.h"

#ifdef GATEWAY_MODBUS_TRACE
#    include <debug.hh>
using ModbusTrace = ConditionalDebug<true, "OT Modbus">;
#endif
#include <errno.h>
#include <locks.hh>
#include <string.h>

namespace
{
    constexpr int Unit = GATEWAY_OT_UNIT;
    static_assert(Unit >= 1 && Unit <= 247);
    DECLARE_AND_DEFINE_CONNECTION_CAPABILITY(otPeer, GATEWAY_OT_HOST, 502, ConnectionTypeTCP);

    // The current libmodbus shim owns one connection and one errno slot.
    FlagLockPriorityInherited transactionLock;
    // libmodbus uses one byte per bit. Reuse this workspace under the lock.
    static_assert(ModbusReply::MaxReadBits >= ModbusOperation::MaxWriteCoils);
    uint8_t bitScratch[ModbusReply::MaxReadBits];

    int last_error()
    {
        int error = modbus_cheriot_last_error();
        return error > 0 ? -error : -EIO;
    }

    int read_bits(modbus_t *ctx, const ModbusOperation &operation, ModbusReply &response)
    {
        const int count = operation.kind == ModbusOperationKind::ReadCoils
                          ? modbus_read_bits(ctx, operation.start, operation.quantity, bitScratch)
                          : modbus_read_input_bits(ctx, operation.start, operation.quantity, bitScratch);
        if (count == operation.quantity)
        {
            auto *packed = response.packed_bits();
            for (int i = 0; i < count; ++i)
            {
                packed[i / 8] |= (bitScratch[i] & 1) << (i % 8);
            }
        }
        return count;
    }

    int transact(const ModbusOperation &operation, ModbusReply &response)
    {
#ifdef GATEWAY_EVENT_LOG
        uint64_t startCycles = rdcycle64();
        auto log_result = [&](int result, OtTrace trace) {
            log_ot_result(operation.requestId, result, (rdcycle64() - startCycles) / (CPU_TIMER_HZ / 1000),
                          trace.stage, trace.wire, trace.bytes);
        };
#endif
        modbus_t *ctx = modbus_new_cheriot_tcp(CONNECTION_CAPABILITY(otPeer));
        if (ctx == nullptr)
        {
            int result = last_error();
#ifdef GATEWAY_EVENT_LOG
            log_result(result, {});
#endif
            return result;
        }

        int rc = modbus_set_slave(ctx, Unit);
        if (rc == 0)
        {
            rc = modbus_connect(ctx);
        }
        if (rc == 0)
        {
            switch (operation.kind)
            {
                case ModbusOperationKind::ReadCoils:
                case ModbusOperationKind::ReadDiscreteInputs:
                    rc = read_bits(ctx, operation, response);
                    break;
                case ModbusOperationKind::ReadInputRegisters:
                    rc = modbus_read_input_registers(ctx, operation.start, operation.quantity,
                                                     response.values);
                    break;
                case ModbusOperationKind::ReadHoldingRegisters:
                    rc = modbus_read_registers(ctx, operation.start, operation.quantity,
                                               response.values);
                    break;
                case ModbusOperationKind::WriteSingleCoil:
                    rc = modbus_write_bit(ctx, operation.start, operation.values[0]);
                    break;
                case ModbusOperationKind::WriteMultipleCoils:
                    for (size_t i = 0; i < operation.quantity; ++i)
                    {
                        bitScratch[i] = operation.coil_value(i);
                    }
                    rc = modbus_write_bits(ctx, operation.start, operation.quantity, bitScratch);
                    break;
                case ModbusOperationKind::WriteSingleRegister:
                    rc = modbus_write_register(ctx, operation.start, operation.values[0]);
                    break;
                case ModbusOperationKind::WriteMultipleRegisters:
                    rc = modbus_write_registers(ctx, operation.start, operation.quantity,
                                                operation.values);
                    break;
                default:
                    break;
            }
        }

        int result = rc < 0 ? last_error() : (rc == operation.quantity ? 0 : -EBADMSG);
#ifdef GATEWAY_EVENT_LOG
        log_result(result, modbus_cheriot_trace(ctx));
#endif
#ifdef GATEWAY_MODBUS_TRACE
        ModbusTrace::log("Function {} at {} quantity {} returned {} (status {})",
                         operation.function, operation.start, operation.quantity, rc, result);
#endif
#ifdef GATEWAY_OT_REPLY_LED
        // A Modbus exception is a device response. Keep the previous fault
        // state until a read or write succeeds.
        bool deviceException = (result <= -EMBXILFUN && result >= -EMBXMEMPAR) ||
                               result == -EMBXGPATH || result == -EMBXGTAR;
        if (!deviceException)
        {
            ot_exchange_status(result == 0);
        }
#endif
        modbus_free(ctx);
        return result;
    }
}

int modbus_ot_execute(const ModbusOperation *input, ModbusReply *reply)
{
    using CHERI::Permission;
    ModbusOperation operation{};
    ModbusReply response{};
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)) ||
        !modbus_claim_buffer<Permission::Load>(input, sizeof(operation)))
    {
        return -EINVAL;
    }

    memcpy(&operation, input, sizeof(operation));
    if (operation.kind == ModbusOperationKind::Unclassified)
    {
        return -EOPNOTSUPP;
    }

    response.kind = operation.kind;
    response.function = operation.function;
    response.start = operation.start;
    response.quantity = operation.quantity;
    if (operation.kind == ModbusOperationKind::WriteSingleRegister ||
        operation.kind == ModbusOperationKind::WriteSingleCoil)
    {
        response.values[0] = operation.values[0];
    }

    if ((operation.kind == ModbusOperationKind::ReadCoils ||
         operation.kind == ModbusOperationKind::ReadDiscreteInputs) &&
        (operation.quantity == 0 || operation.quantity > ModbusReply::MaxReadBits))
    {
        return -EBADMSG;
    }

    if (operation.kind == ModbusOperationKind::WriteMultipleCoils &&
        (operation.quantity == 0 || operation.quantity > ModbusOperation::MaxWriteCoils))
    {
        return -EBADMSG;
    }

    LockGuard guard{transactionLock};
    int result = transact(operation, response);
    if (result != 0)
    {
        return result;
    }
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
    {
        return -EINVAL;
    }
    memcpy(reply, &response, sizeof(response));
    return 0;
}
