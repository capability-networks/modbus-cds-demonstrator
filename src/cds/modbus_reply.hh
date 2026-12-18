#pragma once

#include "modbus_operation.h"

#include <string.h>

inline void modbus_write_u16(uint8_t *out, uint16_t value)
{
    out[0] = value >> 8;
    out[1] = value;
}

inline size_t modbus_encode_reply(const ModbusReply &reply, uint8_t *out)
{
    out[0] = reply.function;
    switch (reply.kind)
    {
        case ModbusOperationKind::ReadCoils:
        case ModbusOperationKind::ReadDiscreteInputs:
        {
            if (reply.quantity == 0 || reply.quantity > ModbusReply::MaxReadBits)
            {
                return 0;
            }
            const size_t bytes = (reply.quantity + 7) / 8;
            out[1] = bytes;
            memcpy(out + 2, reply.packed_bits(), bytes);
            return 2 + bytes;
        }
        case ModbusOperationKind::ReadHoldingRegisters:
        case ModbusOperationKind::ReadInputRegisters:
            if (reply.quantity == 0 || reply.quantity > ModbusReply::MaxReadRegisters)
            {
                return 0;
            }
            out[1] = 2 * reply.quantity;
            for (size_t i = 0; i < reply.quantity; ++i)
            {
                modbus_write_u16(out + 2 + 2 * i, reply.values[i]);
            }
            return 2 + 2 * reply.quantity;
        case ModbusOperationKind::WriteSingleCoil:
            modbus_write_u16(out + 1, reply.start);
            modbus_write_u16(out + 3, reply.values[0] == 0 ? 0 : 0xff00);
            return 5;
        case ModbusOperationKind::WriteMultipleCoils:
        case ModbusOperationKind::WriteSingleRegister:
        case ModbusOperationKind::WriteMultipleRegisters:
            modbus_write_u16(out + 1, reply.start);
            modbus_write_u16(out + 3, reply.kind == ModbusOperationKind::WriteSingleRegister
                                 ? reply.values[0] : reply.quantity);
            return 5;
        default:
            return 0;
    }
}
