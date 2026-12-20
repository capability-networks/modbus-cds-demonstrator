#!/usr/bin/env python3
"""Serve a local web client for the Sonata Modbus demonstrator."""

import argparse
from functools import partial
from http.client import HTTPException, HTTPSConnection
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from ipaddress import IPv4Address
import json
from pathlib import Path
import socket
import ssl
import struct
import threading

from pymodbus.client import ModbusTcpClient
from pymodbus.exceptions import ModbusException


PUMP_SETPOINT_PATH = "/api/v1/pumps/pump-1/speed-setpoint"
PUMP_SETPOINT_REGISTER = 15
OCCUPANCY_REGISTER = 0
CONFIDENCE_THRESHOLD_REGISTER = 1
MAX_CONFIDENCE_THRESHOLD = 1000


class ReadError(Exception):
    """The selected endpoint could not complete the requested operation."""

    #: Status the proxy reports. 502 means the endpoint never gave a usable
    #: answer; a status the gateway actually returned is forwarded unchanged.
    status = 502

    def __init__(self, message, status=None):
        super().__init__(message)
        if status is not None:
            self.status = status


class GatewayDenied(ReadError):
    """The gateway policy rejected the operation."""

    status = 403


class SonataConnection(HTTPSConnection):
    def __init__(self, address, context):
        super().__init__("sonata.test", port=443, timeout=10, context=context)
        self.address = address
        self.tls_context = context

    def connect(self):
        # Dial the board's IP while verifying the certificate for sonata.test.
        with socket.create_connection((self.address, self.port), self.timeout) as raw:
            self.sock = self.tls_context.wrap_socket(raw, server_hostname=self.host)


class GatewayConnection:
    """One reused, mutually authenticated TLS connection to Sonata.

    Sonata completes a full TLS handshake per connection and that dominates
    request latency, so a session shares one connection and omits
    ``Connection: close`` to let the gateway keep it alive. The gateway serves
    one client at a time, so requests are serialised here as well.
    """

    def __init__(self, address, context):
        self.address = address
        self.context = context
        self.lock = threading.Lock()
        self.connection = None

    def __enter__(self):
        return self

    def __exit__(self, *exc_info):
        self.close()

    def close(self):
        with self.lock:
            self.discard()

    def discard(self):
        if self.connection is not None:
            self.connection.close()
            self.connection = None

    def exchange(self, method, path, body=None, headers=None):
        with self.lock:
            # The gateway bounds the requests it serves per connection, so a
            # pooled socket it has already closed fails once and is retried on
            # a fresh one.
            for attempt in range(2):
                try:
                    if self.connection is None:
                        self.connection = SonataConnection(self.address, self.context)
                        self.connection.connect()
                    self.connection.request(method, path, body, headers or {})
                    response = self.connection.getresponse()
                    return response.status, response.reason, response.read(254)
                except (OSError, HTTPException):
                    self.discard()
                    if attempt:
                        raise

    def modbus(self, request):
        status, reason, payload = self.exchange(
            "POST", "/modbus", request,
            {"Content-Type": "application/octet-stream"},
        )
        if status == 403:
            raise GatewayDenied("Blocked by the gateway policy (HTTP 403).")
        if status != 200:
            raise ReadError(f"Sonata returned HTTP {status} {reason}.", status)
        return payload

    def read_registers(self, start, count):
        pdu = self.modbus(struct.pack(">BHH", 3, start, count))
        if len(pdu) != 2 + 2 * count or pdu[:2] != bytes((3, 2 * count)):
            raise ReadError("Sonata returned an unexpected Modbus response.")
        return list(struct.unpack(f">{count}H", pdu[2:]))

    def write_register(self, start, value):
        pdu = struct.pack(">BHH", 6, start, value)
        if self.modbus(pdu) != pdu:
            raise ReadError("Sonata returned an unexpected write acknowledgement.")

    def setpoint(self, value=None):
        if value is None:
            method, body, headers = "GET", None, {}
        else:
            method = "PUT"
            body = json.dumps({"value": value})
            headers = {"Content-Type": "application/json"}
        status, reason, payload = self.exchange(method, PUMP_SETPOINT_PATH, body, headers)
        if status == 403:
            raise GatewayDenied("Blocked by the gateway policy (HTTP 403).")
        if status != 200:
            raise ReadError(f"Sonata returned HTTP {status} {reason}.", status)
        try:
            result = json.loads(payload[:65])
        except (ValueError, UnicodeError) as exc:
            raise ReadError("Sonata returned an invalid setpoint response.") from exc
        reported = result.get("value") if isinstance(result, dict) else None
        if (type(reported) is not int or not 0 <= reported <= 65535
                or (value is not None and reported != value)):
            raise ReadError("Sonata returned an unexpected setpoint value.")
        return reported


def read_gateway(address, context, start, count):
    with GatewayConnection(address, context) as gateway:
        return gateway.read_registers(start, count)


def read_ot(address, port, unit, start, count):
    with ModbusTcpClient(address, port=port, timeout=3, retries=0) as client:
        response = client.read_holding_registers(start, count=count, device_id=unit)
        if response.isError():
            raise ReadError(f"OT device returned Modbus exception {response.exception_code}.")
        if len(response.registers) != count:
            raise ReadError("The OT device returned an unexpected register count.")
        return response.registers


def write_gateway(address, context, start, value):
    with GatewayConnection(address, context) as gateway:
        gateway.write_register(start, value)


def write_ot(address, port, unit, start, value):
    with ModbusTcpClient(address, port=port, timeout=3, retries=0) as client:
        response = client.write_register(start, value, device_id=unit)
        if response.isError():
            raise ReadError(f"OT device returned Modbus exception {response.exception_code}.")
        if response.address != start or response.registers != [value]:
            raise ReadError("The OT device returned an unexpected write acknowledgement.")


def pump_setpoint(address, context, value=None):
    with GatewayConnection(address, context) as gateway:
        return gateway.setpoint(value)


def operation(config, gateway, request):
    if not isinstance(request, dict):
        raise ValueError("Expected a JSON object.")
    route = request.get("route")
    demo = request.get("demo")
    if demo is None:
        # Keep compatibility with clients that still send the former field.
        demo = "pump" if request.get("resource") == "pump" else "raw"
    if demo not in ("occupancy", "pump", "raw"):
        raise ValueError("Select a demo.")
    action = request.get("action", "read")
    if route not in ("gateway", "ot"):
        raise ValueError("Select a connection.")
    if route == "gateway":
        # Bound methods keep reusing the one authenticated connection.
        target = ()
        read, write = gateway.read_registers, gateway.write_register
        setpoint = gateway.setpoint
        endpoint = f"HTTPS · {config.gateway_ip}:443"
    else:
        target = (str(config.ot_ip), config.ot_port, config.unit)
        read, write = read_ot, write_ot
        setpoint = None
        endpoint = f"Modbus TCP · {config.ot_ip}:{config.ot_port} · unit {config.unit}"

    if demo == "occupancy":
        if action == "read_detection":
            start = OCCUPANCY_REGISTER
            values = read(*target, start, 1)
            value = values[0]
            if value not in (0, 1):
                raise ReadError("The occupancy register returned a value other than 0 or 1.")
            summary = "Person detected" if value else "No person detected"
        elif action == "read_threshold":
            start = CONFIDENCE_THRESHOLD_REGISTER
            values = read(*target, start, 1)
            summary = f"Minimum confidence: {values[0] / 10:.1f}%"
        elif action == "write_threshold":
            value = request.get("threshold")
            if type(value) is not int or not 0 <= value <= MAX_CONFIDENCE_THRESHOLD:
                raise ValueError("Choose a confidence threshold from 0.0% to 100.0%.")
            start = CONFIDENCE_THRESHOLD_REGISTER
            write(*target, start, value)
            values = [value]
            summary = f"Confidence threshold set to {value / 10:g}%"
        else:
            raise ValueError("Select an occupancy operation.")
        return {
            "demo": demo,
            "action": action,
            "values": values,
            "start": start,
            "endpoint": endpoint,
            "summary": summary,
        }

    pump = demo == "pump"
    start = PUMP_SETPOINT_REGISTER if pump else request.get("start")
    if type(start) is not int or not 0 <= start <= 65535:
        raise ValueError("Use a register address between 0 and 65535.")

    if action == "read":
        count = 1 if pump else request.get("count")
        if type(count) is not int or not 1 <= count <= 125 or start + count > 65536:
            raise ValueError("Use a count of 1–125 within the address range.")
        values = ([setpoint()] if pump and route == "gateway"
                  else read(*target, start, count))
    elif action == "write":
        value = request.get("value")
        if type(value) is not int or not 0 <= value <= 65535:
            raise ValueError("Use a register value between 0 and 65535.")
        if pump and route == "gateway":
            setpoint(value)
        else:
            write(*target, start, value)
        values = [value]
    else:
        raise ValueError("Select a register operation.")
    if pump:
        summary = (f"Pump setpoint set to {values[0]}" if action == "write"
                   else f"Pump setpoint: {values[0]}")
    elif action == "write":
        summary = f"Register {start} set to {values[0]}"
    else:
        summary = f"{len(values)} register{'s' if len(values) != 1 else ''} read"
    return {
        "demo": demo,
        "action": action,
        "values": values,
        "start": start,
        "endpoint": endpoint,
        "summary": summary,
    }


class WebClientHandler(BaseHTTPRequestHandler):
    def __init__(self, *args, execute, page, **kwargs):
        self.execute = execute
        self.page = page
        super().__init__(*args, **kwargs)

    def send_bytes(self, status, content_type, body):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, status, payload):
        self.send_bytes(status, "application/json", json.dumps(payload).encode())

    def do_GET(self):
        if self.path == "/":
            self.send_bytes(200, "text/html; charset=utf-8", self.page)
        elif self.path == "/assets/capability-networks-logo-stacked-words.svg":
            logo = Path(__file__).with_name("assets") / "capability-networks-logo-stacked-words.svg"
            self.send_bytes(200, "image/svg+xml", logo.read_bytes())
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path != "/api/registers":
            self.send_error(404)
            return
        port = self.server.server_port
        host = self.headers.get("Host")
        origin = self.headers.get("Origin")
        if host not in (f"127.0.0.1:{port}", f"localhost:{port}") or (
            origin is not None and origin != f"http://{host}"
        ):
            self.send_json(403, {"error": "Open the web client on localhost."})
            return
        if self.headers.get_content_type() != "application/json":
            self.send_json(415, {"error": "Expected JSON."})
            return

        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 1 <= size <= 1024:
                raise ValueError("Invalid request size.")
            request = json.loads(self.rfile.read(size))
            result = self.execute(request)
        except ValueError as exc:
            self.send_json(400, {"error": str(exc)})
        except GatewayDenied as exc:
            self.send_json(exc.status, {"error": str(exc), "code": "policy_denied"})
        except ReadError as exc:
            # Carries the gateway's own status, so a 503 or 504 reaches the
            # browser instead of being flattened into an opaque 502.
            self.send_json(exc.status, {"error": str(exc)})
        except (OSError, HTTPException, ModbusException) as exc:
            self.send_json(502, {"error": str(exc)})
        else:
            self.send_json(200, result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gateway-ip", type=IPv4Address, default="192.168.1.248")
    parser.add_argument("--cert", type=Path, required=True, help="Sonata's TLS certificate")
    parser.add_argument("--client-cert", type=Path, required=True, help="Enrolled client certificate")
    parser.add_argument("--client-key", type=Path, required=True, help="Enrolled client private key")
    parser.add_argument("--ot-ip", type=IPv4Address, default="192.168.10.11")
    parser.add_argument("--ot-port", type=int, default=502)
    parser.add_argument("--unit", type=int, default=1)
    parser.add_argument("--web-bind", type=IPv4Address, default="127.0.0.1")
    parser.add_argument("--web-port", type=int, default=8080)
    config = parser.parse_args()
    if not 1 <= config.unit <= 247:
        parser.error("--unit must be between 1 and 247")
    if not all(1 <= port <= 65535 for port in (config.web_port, config.ot_port)):
        parser.error("ports must be between 1 and 65535")
    try:
        context = ssl.create_default_context(cafile=str(config.cert))
        context.minimum_version = ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(str(config.client_cert), str(config.client_key))
    except OSError as exc:
        parser.error(str(exc))

    page = Path(__file__).with_name("modbus_web_client.html").read_bytes()
    gateway = GatewayConnection(str(config.gateway_ip), context)
    handler = partial(WebClientHandler, execute=partial(operation, config, gateway), page=page)
    server_address = (str(config.web_bind), config.web_port)
    with gateway, ThreadingHTTPServer(server_address, handler) as server:
        print(f"Open http://127.0.0.1:{server.server_port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
