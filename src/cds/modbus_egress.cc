#include "modbus_egress.h"

#include "modbus_buffer.hh"
#include "modbus_ot_endpoint.h"

#ifdef GATEWAY_MODBUS_TRACE
#    include <debug.hh>
using ModbusTrace = ConditionalDebug<true, "Modbus egress">;
#endif
#include <errno.h>
#include <string.h>

int modbus_egress_execute(const ModbusOperation *input, ModbusReply *reply)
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

    auto *request = static_cast<const ModbusOperation *>(cheri_permissions_and(
      cheri_bounds_set(&operation, sizeof(operation)), CHERI_PERM_LOAD));
    auto *out = static_cast<ModbusReply *>(cheri_permissions_and(
      cheri_bounds_set(&response, sizeof(response)), CHERI_PERM_STORE));
    int result = modbus_ot_execute(request, out);
    if (result != 0)
    {
        return result;
    }

    if (response.kind != operation.kind || response.function != operation.function ||
        response.start != operation.start || response.quantity != operation.quantity ||
        ((operation.kind == ModbusOperationKind::WriteSingleRegister ||
          operation.kind == ModbusOperationKind::WriteSingleCoil) &&
         response.values[0] != operation.values[0]))
    {
#ifdef GATEWAY_MODBUS_TRACE
        ModbusTrace::log("Reply mismatch for function {} at {} quantity {}",
                         operation.function, operation.start, operation.quantity);
#endif
        return -EBADMSG;
    }
    if (!modbus_claim_buffer<Permission::Store>(reply, sizeof(response)))
    {
        return -EINVAL;
    }
    memcpy(reply, &response, sizeof(response));
    return 0;
}
