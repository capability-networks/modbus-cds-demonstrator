#include "modbus_operation.h"

#include <NetAPI.h>
#include <allocator.h>
#include <cheri.hh>
#include <debug.hh>
#include <errno.h>
#include <thread.h>

namespace
{
	constexpr uint16_t ModbusPort = 502;
	constexpr size_t HeaderSize = 7;
	constexpr Ticks IdleBudget = 10 * TICK_RATE_HZ;
	constexpr Ticks FrameBudget = 5 * TICK_RATE_HZ;
	constexpr uint8_t IllegalFunction = 1;

	using Debug = ConditionalDebug<MODBUS_TCP_INGRESS_TRACE, "Modbus TCP ingress">;

	// Serve one client at a time and leave room for one pending connection
	// while the network stack finishes releasing the previous socket.
	DECLARE_AND_DEFINE_BIND_CAPABILITY(modbusListener, false, ModbusPort, 2);

	bool receive_exact(Socket socket, Timeout &timeout, uint8_t *buffer, size_t length)
	{
		while (length != 0)
		{
			auto *output = cheri_permissions_and(
			  cheri_bounds_set(buffer, length), CHERI_PERM_STORE);
			const int read = network_socket_receive_preallocated(&timeout, socket, output, length);
			if (read <= 0 || static_cast<size_t>(read) > length)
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

	bool serve_frame(Socket socket)
	{
		uint8_t frame[HeaderSize + ModbusMaxPduLength];
		Timeout idle{IdleBudget};
		if (!receive_exact(socket, idle, frame, 1))
		{
			return false;
		}

		Timeout deadline{FrameBudget};
		if (!receive_exact(socket, deadline, frame + 1, HeaderSize - 1))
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
		if (!receive_exact(socket, deadline, frame + HeaderSize, length - 1))
		{
			return false;
		}

		const uint8_t function = frame[HeaderSize];
		if (function == 0 || (function & 0x80) != 0)
		{
			return false;
		}

		// The framing demo only returns a local exception. Preserve the
		// request's transaction and unit IDs in the response header.
		frame[4] = 0;
		frame[5] = 3;
		frame[HeaderSize] = function | 0x80;
		frame[HeaderSize + 1] = IllegalFunction;
		Timeout replyBudget{FrameBudget};
		return send_exact(socket, replyBudget, frame, HeaderSize + 2);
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
				while (serve_frame(socket))
				{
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
