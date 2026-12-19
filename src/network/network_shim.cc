#include "network_shim.h"

#include <allocator.h>
#include <cheri.hh>
#include <errno.h>
#include <limits.h>
#include <locks.hh>
#include <stdlib.h>
#include <string.h>
#include <thread.h>

namespace
{
    FlagLockPriorityInherited socketLock;
    Socket socket;
    NetworkConnection connectionId;
    uint16_t owner;
    bool retired;
#ifdef GATEWAY_EVENT_LOG
    uint16_t localPort, sentBytes;
#endif

    bool owns_connection(NetworkConnection connection)
    {
        return cheri_tag_get(socket) && connection == connectionId &&
               owner == thread_id_get();
    }

    int close_socket(Timeout &timeout)
    {
        retired = true;
        int result = network_socket_close(&timeout, MALLOC_CAPABILITY, socket);
        if (result == 0 || result == -ENOTRECOVERABLE)
        {
            socket = nullptr;
        }
        return result;
    }

    int receive(Timeout &timeout, void *buffer, size_t length)
    {
        void *out = cheri_permissions_and(cheri_bounds_set(buffer, length), CHERI_PERM_STORE);
        int result = network_socket_receive_preallocated(&timeout, socket, out, length);
        if (result > static_cast<int>(length))
        {
            close_socket(timeout);
            return -ECONNRESET;
        }
        if (result == 0 || result == -ENOTCONN)
        {
            close_socket(timeout);
            return -ECONNRESET;
        }
        return result;
    }
}

int network_shim_connect(ConnectionCapability peer, Ticks budget)
{
    if (!cheri_tag_get(peer))
    {
        return -EINVAL;
    }
    Timeout timeout{budget};
    LockGuard guard{socketLock, &timeout};
    if (!guard)
    {
        return -ETIMEDOUT;
    }
    if (cheri_tag_get(socket))
    {
        if (!retired)
        {
            return -EBUSY;
        }
        int result = close_socket(timeout);
        if (cheri_tag_get(socket))
        {
            return result;
        }
    }
    if (connectionId == INT_MAX)
    {
        return -EOVERFLOW;
    }
    network_start();
    socket = network_socket_connect_tcp(&timeout, MALLOC_CAPABILITY, peer);
    if (!cheri_tag_get(socket))
    {
        // NetAPI returns an untagged socket for all connection failures.
        return timeout.may_block() ? -ECONNREFUSED : -ETIMEDOUT;
    }
#ifdef GATEWAY_EVENT_LOG
    int port = network_socket_local_port(socket);
    localPort = port > 0 ? static_cast<uint16_t>(port) : 0;
    sentBytes = 0;
#endif
    retired = false;
    owner = thread_id_get();
    return ++connectionId;
}

#ifdef GATEWAY_EVENT_LOG
uint32_t network_shim_progress(NetworkConnection connection)
{
    LockGuard guard{socketLock};
    // A failed send or receive may already have retired this socket.
    if (connection <= 0 || connection != connectionId || owner != thread_id_get())
    {
        return 0;
    }
    return (static_cast<uint32_t>(localPort) << 16) | sentBytes;
}
#endif

int network_shim_close(NetworkConnection connection, Ticks budget)
{
    Timeout timeout{budget};
    LockGuard guard{socketLock, &timeout};
    if (!guard)
    {
        return -ETIMEDOUT;
    }
    return owns_connection(connection) ? close_socket(timeout) : -EBADF;
}

int network_shim_send(NetworkConnection connection, const void *data,
                      size_t length, Ticks budget)
{
    using namespace CHERI;
    if (length == 0 || length > NetworkMaxAdu ||
        !check_pointer<PermissionSet{Permission::Load}>(data, length))
    {
        return -EINVAL;
    }

    Timeout timeout{budget};
    LockGuard guard{socketLock, &timeout};
    if (!guard)
    {
        return -ETIMEDOUT;
    }
    if (!owns_connection(connection) || retired)
    {
        return -EBADF;
    }

    // Copy before passing the data into TCPIP. Claim heap inputs during the copy.
    if (heap_claim_ephemeral(&timeout, data) != 0 ||
        !check_pointer<PermissionSet{Permission::Load}>(data, length))
    {
        return -EPERM;
    }
    uint8_t buffer[NetworkMaxAdu];
    memcpy(buffer, data, length);
    size_t sent = 0;
    while (sent < length)
    {
        size_t remaining = length - sent;
        void *chunk = cheri_permissions_and(cheri_bounds_set(buffer + sent, remaining),
                                      CHERI_PERM_LOAD);
        ssize_t result = network_socket_send(&timeout, socket, chunk, remaining);
        if (result > static_cast<ssize_t>(remaining))
        {
            close_socket(timeout);
            return -ECONNRESET;
        }
        if (result <= 0)
        {
            if (sent != 0 || result == -ENOTCONN)
            {
                close_socket(timeout);
                return -ECONNRESET;
            }
            return result == 0 ? -ETIMEDOUT : static_cast<int>(result);
        }
        sent += result;
#ifdef GATEWAY_EVENT_LOG
        sentBytes = static_cast<uint16_t>(sent);
#endif
    }
    return static_cast<int>(sent);
}

int network_shim_receive(NetworkConnection connection, void *data,
                         size_t length, Ticks budget)
{
    using namespace CHERI;
    if (length == 0 || length > NetworkMaxAdu ||
        !check_pointer<PermissionSet{Permission::Store}>(data, length))
    {
        return -EINVAL;
    }
    Timeout timeout{budget};
    LockGuard guard{socketLock, &timeout};
    if (!guard)
    {
        return -ETIMEDOUT;
    }
    if (!owns_connection(connection) || retired)
    {
        return -EBADF;
    }
    uint8_t buffer[NetworkMaxAdu];
    int result = receive(timeout, buffer, length);
    if (result > 0)
    {
        // Claim after the blocking read, immediately before writing.
        if (heap_claim_ephemeral(&timeout, data) != 0 ||
            !check_pointer<PermissionSet{Permission::Store}>(data, result))
        {
            close_socket(timeout);
            return -ECONNRESET;
        }
        memcpy(data, buffer, result);
    }
    return result;
}

int network_shim_flush(NetworkConnection connection)
{
    Timeout timeout{0};
    LockGuard guard{socketLock, &timeout};
    if (!guard)
    {
        return -EBUSY;
    }
    if (!owns_connection(connection) || retired)
    {
        return -EBADF;
    }
    uint8_t buffer[NetworkMaxAdu];
    int total = 0;
    while (total <= INT_MAX - NetworkMaxAdu)
    {
        int result = receive(timeout, buffer, sizeof(buffer));
        if (result == -ETIMEDOUT || result == -EAGAIN)
        {
            return total;
        }
        if (result < 0)
        {
            return result;
        }
        total += result;
    }
    return -EOVERFLOW;
}
