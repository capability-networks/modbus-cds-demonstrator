/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "modbus.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    modbus_t *ctx;
    modbus_mapping_t *mapping;
    uint8_t response[MODBUS_MAX_ADU_LENGTH];
    uint8_t *request;
    int sockets[2];

    if (size > MODBUS_MAX_ADU_LENGTH)
        return 0;
    /* Exact allocation lets ASan detect reads beyond a truncated request. */
    request = malloc(size ? size : 1);
    ctx = modbus_new_tcp("127.0.0.1", 1502);
    mapping = modbus_mapping_new(256, 256, 256, 256);
    if (!request || !ctx || !mapping)
        abort();
    memcpy(request, data, size);
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == -1)
        abort();
    modbus_set_socket(ctx, sockets[0]);
    modbus_set_response_timeout(ctx, 0, 1000);
    modbus_set_byte_timeout(ctx, 0, 1000);
    modbus_set_indication_timeout(ctx, 0, 1000);

    /* EOF bounds truncated frames without a peer thread or listening port. */
    if (size && send(sockets[1], data, size, 0) != (ssize_t) size)
        abort();
    if (shutdown(sockets[1], SHUT_WR) == -1)
        abort();
    modbus_receive(ctx, response);
    /* Also cover direct callers passing malformed/truncated ADUs. */
    modbus_reply(ctx, request, (int) size, mapping);

    modbus_close(ctx);
    close(sockets[1]);
    modbus_free(ctx);
    modbus_mapping_free(mapping);
    free(request);
    return 0;
}
