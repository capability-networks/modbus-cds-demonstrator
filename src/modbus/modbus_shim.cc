// SPDX-License-Identifier: LGPL-2.1-or-later

#include "modbus_shim.h"
#include "modbus-private.h"
#include "modbus-tcp.h"
#include "../network/network_shim.h"

#include <stdlib.h>
#include <thread.h>
#include <platform-time.h>

int modbus_cheriot_errno;

namespace
{
    struct BackendData
    {
        ConnectionCapability peer;
        NetworkConnection connection;
        uint16_t transaction;
        uint64_t deadline;
        bool hasDeadline;
#ifdef GATEWAY_EVENT_LOG
        OtStage stage;
        NetworkConnection traceConnection;
        uint16_t receivedBytes;
#endif
    };

    BackendData &data(modbus_t *ctx)
    {
        return *static_cast<BackendData *>(ctx->backend_data);
    }

    Ticks ticks(uint64_t microseconds)
    {
        constexpr uint64_t MaxTicks = UnlimitedTimeout - 1;
        constexpr uint64_t MicrosPerSecond = 1000000;
        if (microseconds / MicrosPerSecond > MaxTicks / TICK_RATE_HZ)
        {
            return MaxTicks;
        }
        uint64_t rounded = (microseconds * TICK_RATE_HZ + MicrosPerSecond - 1) /
                           MicrosPerSecond;
        return rounded > MaxTicks ? MaxTicks : static_cast<Ticks>(rounded);
    }

    uint64_t microseconds(const timeval &timeout)
    {
        return uint64_t(timeout.tv_sec) * 1000000 + timeout.tv_usec;
    }

    uint64_t monotonic_microseconds()
    {
        uint64_t cycles = platform_monotonic_time_read();
        return (cycles / CPU_TIMER_HZ) * 1000000 +
               (cycles % CPU_TIMER_HZ) * 1000000 / CPU_TIMER_HZ;
    }

    int translate(int result)
    {
        if (result >= 0)
        {
            return result;
        }
        errno = -result;
        return -1;
    }

    int set_slave(modbus_t *ctx, int slave)
    {
        int maximum = (ctx->quirks & MODBUS_QUIRK_MAX_SLAVE) ? 255 : 247;
        if (slave < 0 || (slave > maximum && slave != MODBUS_TCP_SLAVE))
        {
            return translate(-EINVAL);
        }
        ctx->slave = slave;
        return 0;
    }

    void put_u16(uint8_t *out, uint16_t value)
    {
        out[0] = value >> 8;
        out[1] = value & 0xff;
    }

    int get_u16(const uint8_t *in)
    {
        return (in[0] << 8) | in[1];
    }

    int build_response(sft_t *sft, uint8_t *out)
    {
        put_u16(out, sft->t_id);
        put_u16(out + 2, 0);
        out[6] = sft->slave;
        out[7] = sft->function;
        return 8;
    }

    int build_request(modbus_t *ctx, int function, int address, int count,
                      uint8_t *out)
    {
        sft_t header{ctx->slave, function, ++data(ctx).transaction};
        build_response(&header, out);
        put_u16(out + 8, address);
        put_u16(out + 10, count);
        return 12;
    }

    int prepare_send(uint8_t *adu, int length)
    {
        put_u16(adu + 4, length - 6);
        return length;
    }

    void close(modbus_t *ctx);

    int check_integrity(modbus_t *ctx, uint8_t *adu, int length)
    {
#ifdef GATEWAY_EVENT_LOG
        data(ctx).stage = OtStage::Validate;
#endif
        if (length < 8 || get_u16(adu + 2) != 0 ||
            get_u16(adu + 4) != length - 6)
        {
            close(ctx);
            return translate(-EMBBADDATA);
        }
        return length;
    }

    int check_confirmation(modbus_t *, const uint8_t *request,
                           const uint8_t *response, int length)
    {
        return length >= 8 && get_u16(request) == get_u16(response) &&
                       get_u16(response + 2) == 0 && request[6] == response[6]
                 ? 0 : translate(-EMBBADDATA);
    }

    int connect(modbus_t *ctx)
    {
        auto &state = data(ctx);
        if (state.connection > 0)
        {
            return 0;
        }
#ifdef GATEWAY_EVENT_LOG
        state.stage = OtStage::Connect;
#endif
        int result = network_shim_connect(state.peer, ticks(microseconds(ctx->response_timeout)));
        if (result < 0)
        {
            return translate(result);
        }
        state.connection = result;
#ifdef GATEWAY_EVENT_LOG
        state.traceConnection = result;
#endif
        return 0;
    }

    unsigned is_connected(modbus_t *ctx)
    {
        if (data(ctx).connection > 0)
        {
            return 1;
        }
        errno = EBADF;
        return 0;
    }

    void close(modbus_t *ctx)
    {
        auto &state = data(ctx);
        if (state.connection > 0)
        {
            network_shim_close(state.connection, ticks(microseconds(ctx->response_timeout)));
            state.connection = 0;
        }
    }

    int transport_result(modbus_t *ctx, int result)
    {
        if (result == -ECONNRESET || result == -EBADF)
        {
            // Close before forgetting the handle. The shim owns one global
            // socket, so dropping the id alone leaves it live and unretired,
            // and every later connect then fails with -EBUSY until reset.
            close(ctx);
        }
        return translate(result);
    }

    ssize_t send(modbus_t *ctx, const uint8_t *adu, int length)
    {
#ifdef GATEWAY_EVENT_LOG
        data(ctx).stage = OtStage::Send;
#endif
        int result = network_shim_send(data(ctx).connection, adu, length,
                                       ticks(microseconds(ctx->response_timeout)));
        return transport_result(ctx, result);
    }

    int receive(modbus_t *ctx, uint8_t *adu)
    {
        return _modbus_receive_msg(ctx, adu, MSG_INDICATION);
    }

    ssize_t receive_timed(modbus_t *ctx, uint8_t *out, int length,
                          const timeval *timeout, int restart, int received)
    {
        auto &state = data(ctx);
#ifdef GATEWAY_EVENT_LOG
        state.stage = received < 7 ? OtStage::ReceiveHeader : OtStage::ReceiveBody;
#endif
        if (received >= 8)
        {
            const uint8_t *header = out - received;
            int aduLength = get_u16(header + 4) + 6;
            if (get_u16(header + 2) != 0 || aduLength > MODBUS_TCP_MAX_ADU_LENGTH ||
                received + length > aduLength)
            {
                close(ctx);
#ifdef GATEWAY_EVENT_LOG
                state.stage = OtStage::Validate;
#endif
                return translate(-EMBBADDATA);
            }
        }
        if (restart)
        {
            state.hasDeadline = timeout != nullptr;
            if (timeout)
            {
                state.deadline = monotonic_microseconds() + microseconds(*timeout);
            }
        }
        Ticks budget = UnlimitedTimeout;
        if (state.hasDeadline)
        {
            uint64_t now = monotonic_microseconds();
            if (!restart && now >= state.deadline)
            {
                // A partial ADU cannot be resumed by the next libmodbus call.
                close(ctx);
                return translate(-ETIMEDOUT);
            }
            budget = ticks(now < state.deadline ? state.deadline - now : 0);
        }
        int result = network_shim_receive(state.connection, out, length, budget);
#ifdef GATEWAY_EVENT_LOG
        if (result > 0)
        {
            state.receivedBytes = static_cast<uint16_t>(received + result);
            // libmodbus may reject a decoded length before its next backend call.
            state.stage = OtStage::Validate;
        }
#endif
        if (result < 0 && received != 0)
        {
            close(ctx);
        }
        return transport_result(ctx, result);
    }

    int flush(modbus_t *ctx)
    {
        return transport_result(ctx, network_shim_flush(data(ctx).connection));
    }

    void free_context(modbus_t *ctx)
    {
        close(ctx);
        free(ctx->backend_data);
        free(ctx);
    }
}

static_assert(NetworkMaxAdu == MODBUS_TCP_MAX_ADU_LENGTH);
extern "C" const modbus_backend_t _modbus_custom_backend{
    .backend_type = _MODBUS_BACKEND_TYPE_TCP,
    .header_length = 7,
    .checksum_length = 0,
    .max_adu_length = MODBUS_TCP_MAX_ADU_LENGTH,
    .set_slave = set_slave,
    .build_request_basis = build_request,
    .build_response_basis = build_response,
    .get_response_tid = get_u16,
    .send_msg_pre = prepare_send,
    .send = send,
    .receive = receive,
    .recv_timed = receive_timed,
    .check_integrity = check_integrity,
    .pre_check_confirmation = check_confirmation,
    .connect = connect,
    .is_connected = is_connected,
    .close = close,
    .flush = flush,
    .free = free_context,
};

void modbus_cheriot_sleep(uint32_t seconds, uint32_t micros)
{
    Timeout timeout{ticks(uint64_t(seconds) * 1000000 + micros)};
    thread_sleep(&timeout, ThreadSleepNoEarlyWake);
}

modbus_t *modbus_new_cheriot_tcp(ConnectionCapability peer)
{
    if (!cheri_tag_get(peer))
    {
        errno = EINVAL;
        return nullptr;
    }
    auto *ctx = static_cast<modbus_t *>(calloc(1, sizeof(modbus_t)));
    if (!ctx)
    {
        errno = ENOMEM;
        return nullptr;
    }
    auto *state = static_cast<BackendData *>(calloc(1, sizeof(BackendData)));
    if (!state)
    {
        free(ctx);
        errno = ENOMEM;
        return nullptr;
    }
    _modbus_init_common(ctx);
    ctx->slave = MODBUS_TCP_SLAVE;
    ctx->backend = &_modbus_custom_backend;
    ctx->backend_data = state;
    state->peer = peer;
    return ctx;
}

#ifdef GATEWAY_EVENT_LOG
OtTrace modbus_cheriot_trace(modbus_t *ctx)
{
    auto &state = data(ctx);
    uint32_t progress = state.traceConnection > 0 ? network_shim_progress(state.traceConnection) : 0;
    return {state.stage, {static_cast<uint16_t>(progress >> 16), state.transaction},
            {static_cast<uint16_t>(progress), state.receivedBytes}};
}
#endif

int modbus_cheriot_last_error(void)
{
    return modbus_cheriot_errno;
}
