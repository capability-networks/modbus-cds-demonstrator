#include "modbus_parser.h"

#include <NetAPI.h>
#include <bearssl.h>
#include <cheri-builtins.h>
#ifdef GATEWAY_MODBUS_TRACE
#	include <debug.hh>
using ModbusTrace = ConditionalDebug<true, "HTTPS ingress">;
#endif
#include <errno.h>
#include <randombytes_wrapper.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string_view>
#include <thread.h>

#include CDS_TLS_CREDENTIALS

namespace
{
	constexpr uint16_t HttpsPort = 443;
	constexpr size_t MaxHeaders = 2048;
	constexpr Ticks RequestBudget = 5 * TICK_RATE_HZ;

	DECLARE_AND_DEFINE_BIND_CAPABILITY(httpsListener, false, HttpsPort, 1);

	// One connection at a time. Keep crypto state and credentials in this compartment.
	br_ssl_server_context server;
	br_skey_decoder_context privateKey;
	alignas(64) unsigned char receiveBuffer[BR_SSL_BUFSIZE_INPUT];
	alignas(64) unsigned char transmitBuffer[1024];
	br_x509_certificate certificates[] = {
		{const_cast<unsigned char *>(cdsTlsCertificate), sizeof(cdsTlsCertificate)}
	};

	struct Transport
	{
		Socket socket;
		Timeout timeout{RequestBudget};
	};

	int receive_record(void *context, unsigned char *buffer, size_t length)
	{
		auto &transport = *static_cast<Transport *>(context);
		auto *out = cheri_permissions_and(cheri_bounds_set(buffer, length), CHERI_PERM_STORE);
		int received = network_socket_receive_preallocated(
		  &transport.timeout, transport.socket, out, length);
		return received > 0 ? received : -1;
	}

	int send_record(void *context, const unsigned char *buffer, size_t length)
	{
		auto &transport = *static_cast<Transport *>(context);
		auto *in = cheri_permissions_and(
		  cheri_bounds_set(const_cast<unsigned char *>(buffer), length), CHERI_PERM_LOAD);
		auto sent = network_socket_send(&transport.timeout, transport.socket, in, length);
		return sent > 0 ? sent : -1;
	}

	bool header_name_is(std::string_view name, std::string_view lower)
	{
		if (name.size() != lower.size())
		{
			return false;
		}
		for (size_t i = 0; i < name.size(); ++i)
		{
			char c = name[i];
			if (c >= 'A' && c <= 'Z')
			{
				c += 'a' - 'A';
			}
			if (c != lower[i])
			{
				return false;
			}
		}
		return true;
	}

	bool header_token(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		       (c >= '0' && c <= '9') ||
		       std::string_view{"!#$%&'*+-.^`_|~"}.find(c) != std::string_view::npos;
	}

	const char *parse_headers(std::string_view headers, size_t &contentLength, bool &hasLength)
	{
		while (!headers.empty())
		{
			auto end = headers.find("\r\n");
			if (end == std::string_view::npos)
			{
				return "400 Bad Request";
			}
			auto line = headers.substr(0, end);
			headers.remove_prefix(end + 2);
			auto colon = line.find(':');
			if (colon == 0 || colon == std::string_view::npos)
			{
				return "400 Bad Request";
			}
			auto name = line.substr(0, colon);
			for (char c : name)
			{
				if (!header_token(c))
				{
					return "400 Bad Request";
				}
			}
			auto value = line.substr(colon + 1);
			for (unsigned char c : value)
			{
				if ((c < 0x20 && c != '\t') || c == 0x7f)
				{
					return "400 Bad Request";
				}
			}
			if (header_name_is(name, "transfer-encoding"))
			{
				return "400 Bad Request";
			}
			if (header_name_is(name, "expect"))
			{
				return "417 Expectation Failed";
			}
			if (!header_name_is(name, "content-length"))
			{
				continue;
			}
			if (hasLength)
			{
				return "400 Bad Request";
			}
			hasLength = true;
			const auto start = value.find_first_not_of(" \t");
			if (start == std::string_view::npos)
			{
				return "400 Bad Request";
			}
			value = value.substr(start, value.find_last_not_of(" \t") - start + 1);
			for (char c : value)
			{
				if (c < '0' || c > '9')
				{
					return "400 Bad Request";
				}
				if (contentLength <= ModbusMaxPduLength)
				{
					contentLength = contentLength * 10 + (c - '0');
				}
			}
		}
		return nullptr;
	}

	void respond(br_sslio_context &io, const char *status, const char *type = nullptr,
	             const void *body = nullptr, size_t length = 0)
	{
		char headers[160];
		int size = snprintf(headers, sizeof(headers),
		                    "HTTP/1.1 %s\r\nContent-Length: %u\r\n%s%s%sConnection: close\r\n\r\n",
		                    status, static_cast<unsigned>(length),
		                    type ? "Content-Type: " : "", type ? type : "",
		                    type ? "\r\n" : "");
		if (size > 0 && static_cast<size_t>(size) < sizeof(headers) &&
		    br_sslio_write_all(&io, headers, size) == 0 &&
		    (length == 0 || br_sslio_write_all(&io, body, length) == 0) &&
		    br_sslio_flush(&io) == 0)
		{
			br_sslio_close(&io);
		}
	}

	void write_u16(uint8_t *out, uint16_t value)
	{
		out[0] = value >> 8;
		out[1] = value;
	}

	size_t encode_reply(const ModbusReply &reply, uint8_t *out)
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
					write_u16(out + 2 + 2 * i, reply.values[i]);
				}
				return 2 + 2 * reply.quantity;
			case ModbusOperationKind::WriteSingleCoil:
				write_u16(out + 1, reply.start);
				write_u16(out + 3, reply.values[0] == 0 ? 0 : 0xff00);
				return 5;
			case ModbusOperationKind::WriteMultipleCoils:
			case ModbusOperationKind::WriteSingleRegister:
			case ModbusOperationKind::WriteMultipleRegisters:
				write_u16(out + 1, reply.start);
				write_u16(out + 3, reply.kind == ModbusOperationKind::WriteSingleRegister
				                     ? reply.values[0] : reply.quantity);
				return 5;
			default:
				return 0;
		}
	}

	const char *modbus_failure(int error)
	{
		switch (error)
		{
			case -EBADMSG: return "400 Bad Request";
			case -EACCES: return "403 Forbidden";
			case -EOPNOTSUPP:
			case -ERANGE: return "422 Unprocessable Content";
			case -ETIMEDOUT: return "504 Gateway Timeout";
			default: return "502 Bad Gateway";
		}
	}

	void handle_request(br_sslio_context &io)
	{
		char request[MaxHeaders];
		size_t used = 0;
		size_t headerEnd = 0;
		while (used < sizeof(request) && headerEnd == 0)
		{
			int count = br_sslio_read(&io, request + used, sizeof(request) - used);
			if (count <= 0)
			{
				return;
			}
			size_t first = used > 3 ? used - 3 : 0;
			used += count;
			for (size_t i = first; i + 4 <= used; ++i)
			{
				if (memcmp(request + i, "\r\n\r\n", 4) == 0)
				{
					headerEnd = i + 4;
					break;
				}
			}
		}
		if (headerEnd == 0)
		{
			respond(io, "431 Request Header Fields Too Large");
			return;
		}

		std::string_view headers{request, headerEnd - 2};
		auto firstLineEnd = headers.find("\r\n");
		auto requestLine = headers.substr(0, firstLineEnd);
		headers.remove_prefix(firstLineEnd + 2);
		size_t contentLength = 0;
		bool hasLength = false;
		if (auto *error = parse_headers(headers, contentLength, hasLength))
		{
			respond(io, error);
			return;
		}

		if (requestLine == "GET /healthz HTTP/1.1")
		{
			if (contentLength != 0)
			{
				respond(io, "400 Bad Request");
				return;
			}
			respond(io, "200 OK", "text/plain", "ok\n", 3);
			return;
		}
		if (requestLine != "POST /modbus HTTP/1.1")
		{
			respond(io, "404 Not Found");
			return;
		}
		if (!hasLength)
		{
			respond(io, "411 Length Required");
			return;
		}
		if (contentLength > ModbusMaxPduLength)
		{
			respond(io, "413 Content Too Large");
			return;
		}

		const size_t buffered = used - headerEnd;
		if (contentLength == 0 || buffered > contentLength)
		{
			respond(io, "400 Bad Request");
			return;
		}
		uint8_t pdu[ModbusMaxPduLength];
		memcpy(pdu, request + headerEnd, buffered);
		if (buffered < contentLength &&
		    br_sslio_read_all(&io, pdu + buffered, contentLength - buffered) != 0)
		{
			return;
		}
		auto *input = static_cast<const uint8_t *>(cheri_permissions_and(
		  cheri_bounds_set(pdu, contentLength), CHERI_PERM_LOAD));
		ModbusReply reply{};
		auto *output = static_cast<ModbusReply *>(cheri_permissions_and(
		  cheri_bounds_set(&reply, sizeof(reply)), CHERI_PERM_STORE));
		int result = modbus_parse_and_execute(input, contentLength, output);
		if (result != 0)
		{
#ifdef GATEWAY_MODBUS_TRACE
			ModbusTrace::log("Modbus request returned {}", result);
#endif
			respond(io, modbus_failure(result));
			return;
		}

		size_t length = encode_reply(reply, pdu);
		if (length == 0)
		{
#ifdef GATEWAY_MODBUS_TRACE
			ModbusTrace::log("Could not encode Modbus reply for function {}", reply.function);
#endif
			respond(io, "502 Bad Gateway");
			return;
		}
		respond(io, "200 OK", "application/octet-stream", pdu, length);
	}

	void serve(Socket socket, const br_ec_private_key *key)
	{
		// ECDHE_ECDSA with AES-128-GCM and TLS 1.2.
		br_ssl_server_init_minf2g(&server, certificates, 1, key);
		// Keep a separate transmit buffer so an oversized request can be
		// rejected even when unread plaintext remains in the receive record.
		br_ssl_engine_set_buffers_bidi(&server.eng, receiveBuffer, sizeof(receiveBuffer),
		                              transmitBuffer, sizeof(transmitBuffer));
		unsigned char entropy[32];
		if (randombytes(entropy) != 0)
		{
			return;
		}
		br_ssl_engine_inject_entropy(&server.eng, entropy, sizeof(entropy));
		for (volatile auto &byte : entropy)
		{
			byte = 0;
		}
		if (!br_ssl_server_reset(&server))
		{
			return;
		}

		Transport transport{socket};
		br_sslio_context io;
		br_sslio_init(&io, &server.eng, receive_record, &transport,
		              send_record, &transport);

		handle_request(io);
	}

	void close_socket(Socket socket)
	{
		int result;
		do
		{
			Timeout timeout{TICK_RATE_HZ};
			result = network_socket_close(&timeout, MALLOC_CAPABILITY, socket);
		} while (result == -ETIMEDOUT);
	}
}

void __cheri_compartment("https_ingress") https_ingress_run()
{
	br_skey_decoder_init(&privateKey);
	br_skey_decoder_push(&privateKey, cdsTlsPrivateKey, sizeof(cdsTlsPrivateKey));
	auto *key = br_skey_decoder_get_ec(&privateKey);
	if (key == nullptr || key->curve != BR_EC_secp256r1)
	{
		return;
	}

	network_start();
	while (true)
	{
		Timeout listenBudget{TICK_RATE_HZ};
		auto listener = network_socket_listen_tcp(
		  &listenBudget, MALLOC_CAPABILITY, STATIC_SEALED_VALUE(httpsListener));
		if (cheri_tag_get(listener))
		{
			while (true)
			{
				Timeout acceptBudget{UnlimitedTimeout};
				NetworkAddress address{};
				uint16_t port;
				auto socket = network_socket_accept_tcp(
				  &acceptBudget, MALLOC_CAPABILITY, listener, &address, &port);
				if (!cheri_tag_get(socket))
				{
					break;
				}
				serve(socket, key);
				close_socket(socket);
			}
			close_socket(listener);
		}
		Timeout retry{TICK_RATE_HZ};
		thread_sleep(&retry);
	}
}
