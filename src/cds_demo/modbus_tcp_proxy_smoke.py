#!/usr/bin/env python3
"""Exercise the single-device Modbus TCP proxy against the demo OT simulator."""

import argparse
from socket import create_connection
from struct import Struct, pack

from pymodbus.client import ModbusTcpClient

UNIT = 1
BUSY_REGISTER = 13
DROPPED_ACK_COUNT = 14
SETPOINT = 15
DROP_ACK_VALUE = 0x10FE
HEADER = Struct(">HHHB")


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def expect_exception(reply, code):
    require(
        getattr(reply, "exception_code", None) == code,
        f"expected Modbus exception 0x{code:02x}, received {reply}",
    )


def read_register(client, address):
    reply = client.read_holding_registers(address, count=1, device_id=UNIT)
    require(not reply.isError(), f"read at {address} failed: {reply}")
    return reply.registers[0]


def check_wire_replies(host, port):
    requests = [
        (0x1234, pack(">BHH", 3, 1, 1), bytes.fromhex("03 02 10 01")),
        (0x5678, pack(">BHH", 6, SETPOINT, 0x1100), bytes.fromhex("86 02")),
        (0xABCD, bytes.fromhex("03 00 01 00"), bytes.fromhex("83 03")),
    ]
    with create_connection((host, port), timeout=5) as sock, sock.makefile("rb") as stream:
        sock.sendall(b"".join(
            HEADER.pack(transaction, 0, len(pdu) + 1, UNIT) + pdu
            for transaction, pdu, _ in requests
        ))
        for transaction, _, expected in requests:
            header = stream.read(HEADER.size)
            require(
                header == HEADER.pack(transaction, 0, len(expected) + 1, UNIT),
                f"unexpected MBAP reply header: {header.hex()}",
            )
            reply = stream.read(len(expected))
            require(reply == expected, f"expected {expected.hex()}, received {reply.hex()}")
    print("PASS success, denial and malformed PDU preserve MBAP framing")


def check_ot_faults(client):
    expect_exception(client.read_holding_registers(BUSY_REGISTER, count=1, device_id=UNIT), 0x06)
    print("PASS OT Device Busy exception is preserved")

    original = read_register(client, SETPOINT)
    require(
        0x1000 <= original <= 0x10FF and original != DROP_ACK_VALUE,
        "restart the fault simulator to reset its setpoint",
    )
    before = read_register(client, DROPPED_ACK_COUNT)
    try:
        expect_exception(client.write_register(SETPOINT, DROP_ACK_VALUE, device_id=UNIT), 0x0B)
        require(read_register(client, SETPOINT) == DROP_ACK_VALUE, "write did not apply")
        after = read_register(client, DROPPED_ACK_COUNT)
        require(after == (before + 1) & 0xFFFF, "simulator did not apply exactly one write")
        print("PASS missing write acknowledgement returns 0x0B without a retry")
    finally:
        if read_register(client, SETPOINT) == DROP_ACK_VALUE:
            reply = client.write_register(SETPOINT, original, device_id=UNIT)
            require(not reply.isError(), f"restore failed: {reply}")
            require(read_register(client, SETPOINT) == original, "restore did not apply")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="Sonata IPv4 address on VLAN 200")
    parser.add_argument("--port", type=int, default=502)
    parser.add_argument("--faults", action="store_true", help="requires simulator --proxy-faults")
    args = parser.parse_args()

    with ModbusTcpClient(args.host, port=args.port, timeout=5, retries=0) as client:
        require(read_register(client, 1) == 0x1001, "unexpected simulator data")
        print("PASS holding-register read via the proxy")

        expect_exception(client.read_holding_registers(1, count=1, device_id=2), 0x0A)
        print("PASS unmapped unit returns Gateway Path Unavailable")

        original = read_register(client, SETPOINT)
        require(0x1000 <= original <= 0x10FF, "simulator value outside the demo limit")
        probe = 0x1042 if original != 0x1042 else 0x1043
        try:
            reply = client.write_register(SETPOINT, probe, device_id=UNIT)
            require(not reply.isError(), f"permitted write failed: {reply}")
            require(read_register(client, SETPOINT) == probe, "permitted write did not apply")
            print("PASS allowed setpoint write and read-back")

            expect_exception(client.write_register(SETPOINT, 0x1100, device_id=UNIT), 0x02)
            require(read_register(client, SETPOINT) == probe, "denied write changed the setpoint")
            print("PASS value outside the policy range denied with no change")
        finally:
            # Reconcile the register before attempting any restore, including
            # when the write was applied but its acknowledgement was lost.
            if read_register(client, SETPOINT) == probe:
                restored = client.write_register(SETPOINT, original, device_id=UNIT)
                require(not restored.isError(), f"restore failed: {restored}")
                require(read_register(client, SETPOINT) == original, "restore did not apply")

        if args.faults:
            check_ot_faults(client)

    check_wire_replies(args.host, args.port)


if __name__ == "__main__":
    main()
