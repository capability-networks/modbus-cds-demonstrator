#include "modbus_operation.h"

#ifdef GATEWAY_MODBUS_TCP_PROXY
#    include "modbus_parser.h"
#    include "modbus_reply.hh"
#    include <modbus.h>
#endif

#include <NetAPI.h>
#include <allocator.h>
#include <cheri.hh>
#include <debug.hh>
#include <errno.h>
#include <platform-time.h>
#include <thread.h>

namespace
{
    constexpr uint16_t ModbusPort = 502;
    constexpr size_t HeaderSize = 7;
    constexpr Ticks IdleBudget = 10 * TICK_RATE_HZ;
    constexpr Ticks FrameBudget = 5 * TICK_RATE_HZ;
    constexpr uint64_t SessionBudget = uint64_t{30} * CPU_TIMER_HZ;
    constexpr size_t MaxFramesPerSession = 32;
    constexpr uint8_t IllegalFunction = 1;

    using Debug = ConditionalDebug<MODBUS_TCP_INGRESS_TRACE, "Modbus TCP ingress">;

    // Serve one client at a time and leave room for one pending connection
    // while the network stack finishes releasing the previous socket.
    DECLARE_AND_DEFINE_BIND_CAPABILITY(modbusListener, false, ModbusPort, 2);

    bool receive_exact(Socket socket, Timeout &timeout, uint64_t sessionDeadline,
                       uint8_t *buffer, size_t length)
    {
        while (length != 0)
        {
            const uint64_t now = platform_monotonic_time_read();
            if (now >= sessionDeadline)
            {
                return false;
            }
            const auto remaining = static_cast<Ticks>(
              (sessionDeadline - now) / TIMERCYCLES_PER_TICK);
            if (timeout.remaining > remaining)
            {
                timeout.remaining = remaining;
            }
            if (!timeout.may_block())
            {
                return false;
            }
            auto *output = cheri_permissions_and(
              cheri_bounds_set(buffer, length), CHERI_PERM_STORE);
            const int read = network_socket_receive_preallocated(&timeout, socket, output, length);
            if (read <= 0 || static_cast<size_t>(read) > length ||
                platform_monotonic_time_read() >= sessionDeadline)
            {
                Debug::log("Receive of {} bytes returned {}", length, read);
                return false;
            }
            buffer += read;
            length -= read;
        }
        return true;
    }

    bool send_exact(Socket socket, Timeout &timeout, uint8_t *buffer, size_t length)
    {
        while (length != 0)
        {
            auto *input = cheri_permissions_and(
              cheri_bounds_set(buffer, length), CHERI_PERM_LOAD);
            const auto sent = network_socket_send(&timeout, socket, input, length);
            if (sent <= 0 || static_cast<size_t>(sent) > length)
            {
                return false;
            }
            buffer += sent;
            length -= sent;
        }
        return true;
    }

    uint16_t read_u16(const uint8_t *bytes)
    {
        return (uint16_t(bytes[0]) << 8) | bytes[1];
    }

    size_t exception_reply(uint8_t *pdu, uint8_t exception)
    {
        pdu[0] |= 0x80;
        pdu[1] = exception;
        return 2;
    }

#ifdef GATEWAY_MODBUS_TCP_PROXY
    // The client-facing unit is an alias for the sole configured OT endpoint.
    constexpr uint8_t ClientUnit = 1;

    uint8_t modbus_exception(int error)
    {
        // libmodbus validates the confirmation before returning these errors.
        if (error <= -EMBXILFUN && error >= -EMBXGTAR &&
            error != -(MODBUS_ENOBASE + MODBUS_EXCEPTION_NOT_DEFINED))
        {
            return -(error + MODBUS_ENOBASE);
        }
        switch (error)
        {
            case -EOPNOTSUPP: return IllegalFunction;
            case -EACCES:
            case -ERANGE: return 0x02; // Illegal Data Address
            case -EBADMSG: return 0x03; // Illegal Data Value
            case -ETIMEDOUT: return 0x0b; // Gateway Target Device Failed to Respond
            default: return 0x04; // Server Device Failure
        }
    }

    size_t proxy_reply(uint8_t unit, uint8_t *pdu, size_t length)
    {
        if (unit != ClientUnit)
        {
            return exception_reply(pdu, 0x0a); // Gateway Path Unavailable
        }
        ModbusReply reply{};
        auto *request = static_cast<const uint8_t *>(cheri_permissions_and(
          cheri_bounds_set(pdu, length), CHERI_PERM_LOAD));
        auto *response = static_cast<ModbusReply *>(cheri_permissions_and(
          cheri_bounds_set(&reply, sizeof(reply)), CHERI_PERM_STORE));
        static uint32_t sequence;
        if (++sequence == 0) ++sequence;
        int result = modbus_parse_and_execute(request, length, response, sequence);
        if (result != 0)
        {
            Debug::log("Modbus request returned {}", result);
            return exception_reply(pdu, modbus_exception(result));
        }
        const auto function = pdu[0];
        if (reply.function == function)
        {
            if (size_t encoded = modbus_encode_reply(reply, pdu))
            {
                return encoded;
            }
        }
        pdu[0] = function;
        return exception_reply(pdu, 0x04);
    }
#endif

    bool serve_frame(Socket socket, uint64_t sessionDeadline)
    {
        uint8_t frame[HeaderSize + ModbusMaxPduLength];
        Timeout idle{IdleBudget};
        if (!receive_exact(socket, idle, sessionDeadline, frame, 1))
        {
            return false;
        }

        Timeout deadline{FrameBudget};
        if (!receive_exact(socket, deadline, sessionDeadline, frame + 1, HeaderSize - 1))
        {
            return false;
        }

        const size_t length = read_u16(frame + 4);
        const uint16_t protocol = read_u16(frame + 2);
        if (protocol != 0 || length < 2 || length > ModbusMaxPduLength + 1)
        {
            Debug::log("Rejected header with protocol {} length {}", protocol, length);
            return false;
        }
        if (!receive_exact(socket, deadline, sessionDeadline,
                           frame + HeaderSize, length - 1))
        {
            return false;
        }

        const uint8_t function = frame[HeaderSize];
        if (function == 0 || (function & 0x80) != 0)
        {
            return false;
        }

        // Preserve the client's transaction and unit IDs.
        // Finish a received request even if the session expires during OT I/O.
#ifdef GATEWAY_MODBUS_TCP_PROXY
        const size_t replyLength = proxy_reply(frame[6], frame + HeaderSize, length - 1);
#else
        const size_t replyLength = exception_reply(frame + HeaderSize, IllegalFunction);
#endif
        frame[4] = 0;
        frame[5] = replyLength + 1;
        Timeout replyBudget{FrameBudget};
        return send_exact(socket, replyBudget, frame, HeaderSize + replyLength);
    }

    void close_socket(Socket socket)
    {
        int result;
        do
        {
            Timeout timeout{TICK_RATE_HZ};
            result = network_socket_close(&timeout, MALLOC_CAPABILITY, socket);
            Debug::log("Socket close returned {}", result);
        } while (result == -ETIMEDOUT);
    }
}

void __cheri_compartment("modbus_tcp_ingress") modbus_tcp_ingress_run()
{
    network_start();
    while (true)
    {
        Timeout listenBudget{TICK_RATE_HZ};
        auto listener = network_socket_listen_tcp(
          &listenBudget, MALLOC_CAPABILITY, STATIC_SEALED_VALUE(modbusListener));
        if (cheri_tag_get(listener))
        {
            Debug::log("Listening on TCP port {}", ModbusPort);
            while (true)
            {
                Timeout acceptBudget{UnlimitedTimeout};
                NetworkAddress address{};
                uint16_t port;
                Debug::log("Waiting for a client");
                auto socket = network_socket_accept_tcp(
                  &acceptBudget, MALLOC_CAPABILITY, listener, &address, &port);
                if (!cheri_tag_get(socket))
                {
                    Debug::log("Accept failed, reopening listener");
                    break;
                }
                Debug::log("Accepted client from port {}", port);
                // A busy client must eventually yield the listener to a pending one.
                const uint64_t sessionDeadline =
                  platform_monotonic_time_read() + SessionBudget;
                for (size_t frames = 0; frames < MaxFramesPerSession; ++frames)
                {
                    if (!serve_frame(socket, sessionDeadline))
                    {
                        break;
                    }
                }
                Debug::log("Closing client from port {}", port);
                close_socket(socket);
            }
            close_socket(listener);
        }
        else
        {
            Debug::log("Could not open listener");
        }
        Timeout retry{TICK_RATE_HZ};
        thread_sleep(&retry);
    }
}
