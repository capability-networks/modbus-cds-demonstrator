#include <NetAPI.h>
#include <bearssl.h>
#include <cheri-builtins.h>
#include <errno.h>
#include <randombytes_wrapper.h>
#include <stdlib.h>
#include <string.h>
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

		char request[MaxHeaders];
		size_t used = 0;
		bool complete = false;
		while (used < sizeof(request))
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
					complete = true;
					break;
				}
			}
			if (complete)
			{
				break;
			}
		}

		constexpr char HealthRequest[] = "GET /healthz HTTP/1.1\r\n";
		constexpr char Ok[] =
		  "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n"
		  "Content-Type: text/plain\r\nConnection: close\r\n\r\nok\n";
		constexpr char NotFound[] =
		  "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
		constexpr char TooLarge[] =
		  "HTTP/1.1 431 Request Header Fields Too Large\r\n"
		  "Content-Length: 0\r\nConnection: close\r\n\r\n";

		int result;
		if (!complete)
		{
			result = br_sslio_write_all(&io, TooLarge, sizeof(TooLarge) - 1);
		}
		else if (used >= sizeof(HealthRequest) - 1 &&
		         memcmp(request, HealthRequest, sizeof(HealthRequest) - 1) == 0)
		{
			result = br_sslio_write_all(&io, Ok, sizeof(Ok) - 1);
		}
		else
		{
			result = br_sslio_write_all(&io, NotFound, sizeof(NotFound) - 1);
		}
		if (result == 0 && br_sslio_flush(&io) == 0)
		{
			br_sslio_close(&io);
		}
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
