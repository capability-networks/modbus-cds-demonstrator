#!/usr/bin/env python3
"""Exercise the Sonata framing-only Modbus TCP listener."""

import argparse
import socket
import struct
import time

from pymodbus.client import ModbusTcpClient

HEADER = struct.Struct(">HHHB")
READ = struct.pack(">BHH", 3, 0, 1)


def frame(transaction, unit=1, protocol=0, length=None):
    return HEADER.pack(
        transaction, protocol, 1 + len(READ) if length is None else length, unit
    ) + READ


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def read_exact(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        require(chunk, "connection closed before the full reply")
        data.extend(chunk)
    return bytes(data)


def expect_exception(sock, transaction, unit):
    reply = read_exact(sock, 9)
    expected = HEADER.pack(transaction, 0, 3, unit) + bytes((0x83, 1))
    require(reply == expected, f"expected {expected.hex()}, received {reply.hex()}")


def expect_close(sock):
    try:
        require(not sock.recv(1), "malformed or timed-out request produced a reply")
    except ConnectionResetError:
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="Sonata IPv4 address on VLAN 200")
    parser.add_argument("--port", type=int, default=502)
    parser.add_argument("--timeouts", action="store_true", help="also test both deadlines")
    args = parser.parse_args()

    def connect(timeout=3):
        return socket.create_connection((args.host, args.port), timeout=timeout)

    with ModbusTcpClient(args.host, port=args.port, timeout=3, retries=0) as client:
        reply = client.read_holding_registers(0, count=1, device_id=1)
        require(getattr(reply, "exception_code", None) == 1, f"unexpected response {reply}")
    print("PASS PyModbus receives Illegal Function")

    with connect() as sock:
        request = frame(0x1234, unit=7)
        for fragment in (request[:3], request[3:9], request[9:]):
            sock.sendall(fragment)
            time.sleep(0.05)
        expect_exception(sock, 0x1234, 7)
        sock.sendall(frame(2) + frame(3, unit=9))
        expect_exception(sock, 2, 1)
        expect_exception(sock, 3, 9)
    print("PASS split and coalesced frames preserve transaction and unit IDs")

    for request in (frame(4, protocol=1), frame(5, length=1), frame(6, length=255)):
        with connect() as sock:
            sock.sendall(request)
            expect_close(sock)
    with connect() as sock:
        sock.sendall(frame(7)[:-1])
        sock.shutdown(socket.SHUT_WR)
        expect_close(sock)
    print("PASS invalid headers and truncated frames close the connection")

    if args.timeouts:
        with connect(8) as sock:
            sock.sendall(frame(8)[:8])
            expect_close(sock)
        with connect(13) as sock:
            expect_close(sock)
        print("PASS incomplete-frame and idle deadlines")

    with connect() as sock:
        sock.sendall(frame(9))
        expect_exception(sock, 9, 1)
    print("PASS listener accepts a new client after errors")


if __name__ == "__main__":
    main()
