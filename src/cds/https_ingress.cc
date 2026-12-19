#include "modbus_parser.h"
#ifdef GATEWAY_EVENT_LOG
#    include "../cds_demo/gateway_log.hh"
#endif
#include "modbus_reply.hh"

#ifdef GATEWAY_HTTPS_STATUS_LED
#    include "../cds_demo/gateway_status.hh"
#endif
#include <NetAPI.h>
#include <bearssl.h>
#include <cheri-builtins.h>
#ifdef GATEWAY_MODBUS_TRACE
#    include <debug.hh>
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
    uint32_t requestId; // One active HTTPS client at a time.
    constexpr uint16_t HttpsPort = 443;
    constexpr size_t MaxHeaders = 2048;
    constexpr uint16_t PumpSpeedSetpoint = 15;
    constexpr size_t MaxSetpointBody = 64;
    constexpr Ticks RequestBudget = 5 * TICK_RATE_HZ;

    DECLARE_AND_DEFINE_BIND_CAPABILITY(httpsListener, false, HttpsPort, 1);

    // One connection at a time. Keep crypto state and credentials in this compartment.
    br_ssl_server_context server;
    br_skey_decoder_context privateKey;
    br_x509_knownkey_context clientKeyValidator;
    alignas(64) unsigned char receiveBuffer[BR_SSL_BUFSIZE_INPUT];
    alignas(64) unsigned char transmitBuffer[1024];
    br_x509_certificate certificates[] = {
        {const_cast<unsigned char *>(cdsTlsCertificate), sizeof(cdsTlsCertificate)}
    };
    br_ec_public_key clientPublicKey = {
        BR_EC_secp384r1,
        const_cast<unsigned char *>(cdsClientPublicKey),
        sizeof(cdsClientPublicKey)
    };
    br_x500_name clientCertificateName = {
        const_cast<unsigned char *>(cdsClientCertificateName),
        sizeof(cdsClientCertificateName)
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

    const char *parse_headers(std::string_view headers, size_t &contentLength,
                              bool &hasLength, std::string_view &contentType)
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
            if (header_name_is(name, "content-type"))
            {
                if (contentType.data() != nullptr)
                {
                    return "400 Bad Request";
                }
                const auto start = value.find_first_not_of(" \t");
                contentType = start == std::string_view::npos
                  ? value.substr(0, 0)
                  : value.substr(start, value.find_last_not_of(" \t") - start + 1);
                continue;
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
                 const void *body = nullptr, size_t length = 0, const char *extra = "")
    {
#ifdef GATEWAY_EVENT_LOG
        unsigned code = (status[0] - '0') * 100 + (status[1] - '0') * 10 + status[2] - '0';
        log_http_response(requestId, code);
#endif
        char headers[160];
        int size = snprintf(headers, sizeof(headers),
                            "HTTP/1.1 %s\r\nContent-Length: %u\r\n%s%s%s%sConnection: close\r\n\r\n",
                            status, static_cast<unsigned>(length),
                            type ? "Content-Type: " : "", type ? type : "",
                            type ? "\r\n" : "", extra);
        if (size > 0 && static_cast<size_t>(size) < sizeof(headers) &&
            br_sslio_write_all(&io, headers, size) == 0 &&
            (length == 0 || br_sslio_write_all(&io, body, length) == 0) &&
            br_sslio_flush(&io) == 0)
        {
            br_sslio_close(&io);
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
            default:
                // A device exception means the OT endpoint answered us, so
                // only a transport or protocol failure is a gateway fault.
                return modbus_device_exception(error) ? "503 Service Unavailable"
                                                      : "502 Bad Gateway";
        }
    }

    int execute_pdu(uint8_t *pdu, size_t length, ModbusReply &reply)
    {
        auto *input = static_cast<const uint8_t *>(cheri_permissions_and(
          cheri_bounds_set(pdu, length), CHERI_PERM_LOAD));
        auto *output = static_cast<ModbusReply *>(cheri_permissions_and(
          cheri_bounds_set(&reply, sizeof(reply)), CHERI_PERM_STORE));
        return modbus_parse_and_execute(input, length, output, requestId);
    }

    void trim_json_whitespace(std::string_view &body)
    {
        auto first = body.find_first_not_of(" \t\r\n");
        body.remove_prefix(first == std::string_view::npos ? body.size() : first);
    }

    bool consume_json(std::string_view &body, std::string_view token)
    {
        trim_json_whitespace(body);
        if (!body.starts_with(token))
        {
            return false;
        }
        body.remove_prefix(token.size());
        return true;
    }

    bool parse_setpoint(std::string_view body, uint16_t &value)
    {
        if (!consume_json(body, "{") || !consume_json(body, "\"value\"") ||
            !consume_json(body, ":"))
        {
            return false;
        }
        trim_json_whitespace(body);
        const auto digits = body.find_first_not_of("0123456789");
        if (digits == 0 || digits == std::string_view::npos || digits > 5 ||
            (digits > 1 && body.front() == '0'))
        {
            return false;
        }
        unsigned parsed = 0;
        for (char digit : body.substr(0, digits))
        {
            parsed = parsed * 10 + (digit - '0');
        }
        body.remove_prefix(digits);
        if (parsed > UINT16_MAX || !consume_json(body, "}"))
        {
            return false;
        }
        trim_json_whitespace(body);
        value = parsed;
        return body.empty();
    }

    void respond_setpoint(br_sslio_context &io, bool writing, uint16_t value)
    {
        uint8_t pdu[5]{static_cast<uint8_t>(writing ? 0x06 : 0x03)};
        modbus_write_u16(pdu + 1, PumpSpeedSetpoint);
        modbus_write_u16(pdu + 3, writing ? value : 1);
        ModbusReply reply{};
        int result = execute_pdu(pdu, sizeof(pdu), reply);
        if (result != 0)
        {
            respond(io, modbus_failure(result));
            return;
        }
        if (reply.function != pdu[0] ||
            (writing ? (reply.kind != ModbusOperationKind::WriteSingleRegister ||
                        reply.start != PumpSpeedSetpoint || reply.values[0] != value)
                     : (reply.kind != ModbusOperationKind::ReadHoldingRegisters ||
                        reply.quantity != 1)))
        {
            respond(io, "502 Bad Gateway");
            return;
        }
        char json[24];
        int length = snprintf(json, sizeof(json), "{\"value\":%u}\n",
                              static_cast<unsigned>(reply.values[0]));
        respond(io, "200 OK", "application/json", json, length, "Cache-Control: no-store\r\n");
    }

    void handle_request(br_sslio_context &io)
    {
        if (++requestId == 0) ++requestId;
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
        std::string_view contentType;
        if (auto *error = parse_headers(headers, contentLength, hasLength, contentType))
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
        constexpr std::string_view SetpointTarget =
          "/api/v1/pumps/pump-1/speed-setpoint HTTP/1.1";
        const auto methodEnd = requestLine.find(' ');
        const bool setpoint = methodEnd != std::string_view::npos &&
                              requestLine.substr(methodEnd + 1) == SetpointTarget;
        const auto method = requestLine.substr(0, methodEnd);
        const size_t buffered = used - headerEnd;
        if (setpoint && method == "GET")
        {
            if (contentLength != 0 || buffered != 0)
            {
                respond(io, "400 Bad Request");
                return;
            }
            respond_setpoint(io, false, 0);
            return;
        }
        if (setpoint && method != "PUT")
        {
            respond(io, "405 Method Not Allowed", nullptr, nullptr, 0, "Allow: GET, PUT\r\n");
            return;
        }
        if (!setpoint && requestLine != "POST /modbus HTTP/1.1")
        {
            respond(io, "404 Not Found");
            return;
        }
        if (!hasLength)
        {
            respond(io, "411 Length Required");
            return;
        }
        if (contentLength > (setpoint ? MaxSetpointBody : ModbusMaxPduLength))
        {
            respond(io, "413 Content Too Large");
            return;
        }

        if (setpoint && !header_name_is(contentType, "application/json"))
        {
            respond(io, "415 Unsupported Media Type");
            return;
        }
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
        if (setpoint)
        {
            uint16_t value;
            if (!parse_setpoint({reinterpret_cast<const char *>(pdu), contentLength}, value))
            {
                respond(io, "400 Bad Request");
                return;
            }
            respond_setpoint(io, true, value);
            return;
        }
        ModbusReply reply{};
        int result = execute_pdu(pdu, contentLength, reply);
        if (result != 0)
        {
#ifdef GATEWAY_MODBUS_TRACE
            ModbusTrace::log("Modbus request returned {}", result);
#endif
            respond(io, modbus_failure(result));
            return;
        }

        size_t length = modbus_encode_reply(reply, pdu);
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
        // Authenticate the one enrolled demo client by proof of possession of
        // its pinned P-384 key. The certificate is only a TLS key carrier.
        br_x509_knownkey_init_ec(&clientKeyValidator, &clientPublicKey, BR_KEYTYPE_SIGN);
        br_ssl_engine_set_x509(&server.eng, &clientKeyValidator.vtable);
        br_ssl_engine_set_default_ecdsa(&server.eng);
        br_ssl_engine_set_hash(&server.eng, br_sha384_ID, &br_sha384_vtable);
        br_ssl_server_set_trust_anchor_names(&server, &clientCertificateName, 1);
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
#ifdef GATEWAY_HTTPS_STATUS_LED
            https_listener_status(true);
#endif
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
#ifdef GATEWAY_HTTPS_STATUS_LED
            https_listener_status(false);
#endif
            close_socket(listener);
        }
        Timeout retry{TICK_RATE_HZ};
        thread_sleep(&retry);
    }
}
