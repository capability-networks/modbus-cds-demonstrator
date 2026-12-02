#!/usr/bin/env python3
"""Exercise the single-device Modbus TCP proxy against the demo OT simulator."""

import argparse

from pymodbus.client import ModbusTcpClient

UNIT = 1
SETPOINT = 15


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="Sonata IPv4 address on VLAN 200")
    parser.add_argument("--port", type=int, default=502)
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


if __name__ == "__main__":
    main()
