#include "modbus_parser.h"

#include "policy_enforcement.h"

#include "modbus_buffer.hh"
#include <errno.h>
#include <modbus-private.h>
#include <string.h>

int modbus_cheriot_errno;

// libmodbus only calls this with link error recovery enabled. The parser's
// in-memory context leaves recovery disabled.
void modbus_cheriot_sleep(uint32_t, uint32_t) {}

namespace
{
    constexpr size_t WriteDataOffset = 1 + 2 + 2 + 1;
    static_assert(ModbusMaxPduLength == MODBUS_MAX_PDU_LENGTH);
    static_assert(ModbusOperation::MaxWriteRegisters == MODBUS_MAX_WRITE_REGISTERS);
    static_assert(ModbusReply::MaxReadBits == MODBUS_MAX_READ_BITS);
    static_assert(ModbusOperation::MaxWriteCoils == MODBUS_MAX_WRITE_BITS);

    struct Input
    {
        const uint8_t *next;
        size_t remaining;
    };

    ssize_t read_bytes(modbus_t *ctx, uint8_t *out, int requested,
                       const timeval *, int, int)
    {
        auto &input = *static_cast<Input *>(ctx->backend_data);
        if (input.remaining < static_cast<size_t>(requested))
        {
            return -1;
        }
        memcpy(out, input.next, requested);
        input.next += requested;
        input.remaining -= requested;
        return requested;
    }

    int check_complete(modbus_t *ctx, uint8_t *, int length)
    {
        auto &input = *static_cast<Input *>(ctx->backend_data);
        return input.remaining == 0 ? length : -1;
    }

    const modbus_backend_t backend{
      .header_length = 0,
      .checksum_length = 0,
      .max_adu_length = MODBUS_MAX_PDU_LENGTH,
      .recv_timed = read_bytes,
      .check_integrity = check_complete,
      .is_connected = [](modbus_t *) -> unsigned { return 1; },
    };

    uint16_t read_u16(const uint8_t *bytes)
    {
        return (uint16_t(bytes[0]) << 8) | bytes[1];
    }
    ModbusOperationKind classify(uint8_t function)
    {
        switch (function)
        {
            case MODBUS_FC_READ_COILS:
                return ModbusOperationKind::ReadCoils;
            case MODBUS_FC_READ_DISCRETE_INPUTS:
                return ModbusOperationKind::ReadDiscreteInputs;
            case MODBUS_FC_READ_HOLDING_REGISTERS:
                return ModbusOperationKind::ReadHoldingRegisters;
            case MODBUS_FC_READ_INPUT_REGISTERS:
                return ModbusOperationKind::ReadInputRegisters;
            case MODBUS_FC_WRITE_SINGLE_COIL:
                return ModbusOperationKind::WriteSingleCoil;
            case MODBUS_FC_WRITE_MULTIPLE_COILS:
                return ModbusOperationKind::WriteMultipleCoils;
            case MODBUS_FC_WRITE_SINGLE_REGISTER:
                return ModbusOperationKind::WriteSingleRegister;
            case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
                return ModbusOperationKind::WriteMultipleRegisters;
            default:
                return ModbusOperationKind::Unclassified;
        }
    }

    bool decode_operation(Input &input, ModbusOperation &request)
    {
        modbus_t ctx{};
        ctx.backend = &backend;
        ctx.backend_data = &input;
        uint8_t parsed[MODBUS_MAX_PDU_LENGTH];
        if (_modbus_receive_msg(&ctx, parsed, MSG_INDICATION) < 0)
        {
            return false;
        }

        request.start = read_u16(parsed + 1);
        if (request.kind == ModbusOperationKind::WriteSingleRegister ||
            request.kind == ModbusOperationKind::WriteSingleCoil)
        {
            const auto value = read_u16(parsed + 3);
            if (request.kind == ModbusOperationKind::WriteSingleCoil &&
                value != 0 && value != 0xff00)
            {
                return false;
            }
            request.quantity = 1;
            request.values[0] = request.kind == ModbusOperationKind::WriteSingleCoil
                                  ? uint16_t(value == 0xff00) : value;
            return true;
        }

        request.quantity = read_u16(parsed + 3);
        const bool isRegisterWrite = request.kind == ModbusOperationKind::WriteMultipleRegisters;
        const bool isCoilWrite = request.kind == ModbusOperationKind::WriteMultipleCoils;
        const bool isBitRead = request.kind == ModbusOperationKind::ReadCoils ||
                               request.kind == ModbusOperationKind::ReadDiscreteInputs;
        const uint16_t limit = isBitRead       ? MODBUS_MAX_READ_BITS :
                               isCoilWrite     ? MODBUS_MAX_WRITE_BITS :
                               isRegisterWrite ? MODBUS_MAX_WRITE_REGISTERS :
                                                 MODBUS_MAX_READ_REGISTERS;
        if (request.quantity == 0 || request.quantity > limit ||
            uint32_t(request.start) + request.quantity > uint32_t{UINT16_MAX} + 1)
        {
            return false;
        }
        if (isCoilWrite)
        {
            const size_t bytes = (request.quantity + 7) / 8;
            const unsigned usedBits = request.quantity % 8;
            if (parsed[WriteDataOffset - 1] != bytes ||
                (usedBits != 0 && (parsed[WriteDataOffset + bytes - 1] >> usedBits) != 0))
            {
                return false;
            }
            for (size_t i = 0; i < bytes; ++i)
            {
                request.values[i / 2] |= uint16_t(parsed[WriteDataOffset + i]) << (8 * (i % 2));
            }
        }
        if (isRegisterWrite)
        {
            if (parsed[WriteDataOffset - 1] != 2 * request.quantity)
            {
                return false;
            }
            for (size_t i = 0; i < request.quantity; ++i)
            {
                request.values[i] = read_u16(parsed + WriteDataOffset + 2 * i);
            }
        }
        return true;
    }
}

int modbus_parse_and_execute(const uint8_t *pdu, size_t length, ModbusReply *reply, uint32_t requestId)
{
    using namespace CHERI;
    if (length == 0 || length > MODBUS_MAX_PDU_LENGTH)
    {
        return -EBADMSG;
    }

    if (!modbus_claim_buffer<Permission::Load>(pdu, length))
    {
        return -EINVAL;
    }

    uint8_t snapshot[MODBUS_MAX_PDU_LENGTH];
    memcpy(snapshot, pdu, length);
    ModbusOperation request{};
    request.requestId = requestId;
    request.function = snapshot[0];
    if (request.function == 0 || (request.function & 0x80) != 0)
    {
        return -EBADMSG;
    }
    request.kind = classify(request.function);
    Input input{snapshot, length};
    if (request.kind != ModbusOperationKind::Unclassified &&
        !decode_operation(input, request))
    {
        return -EBADMSG;
    }

    auto *operation = static_cast<const ModbusOperation *>(cheri_permissions_and(
      cheri_bounds_set(&request, sizeof(request)), CHERI_PERM_LOAD));
    ModbusReply response{};
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
    {
        return -EINVAL;
    }
    auto *out = static_cast<ModbusReply *>(cheri_permissions_and(
      cheri_bounds_set(&response, sizeof(response)), CHERI_PERM_STORE));
    int result = modbus_enforce_operation(operation, out);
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
