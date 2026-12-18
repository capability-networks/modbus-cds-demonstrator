#!/usr/bin/env python3
"""Run the demonstrator's simulated OT register device over Modbus TCP."""

import argparse
from struct import pack

from pymodbus.constants import ExcCodes
from pymodbus.datastore import (
    ModbusDeviceContext,
    ModbusSequentialDataBlock,
    ModbusServerContext,
)
from pymodbus.pdu import ExceptionResponse, ModbusPDU
from pymodbus.server import StartTcpServer


SUPPORTED_FUNCTIONS = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0F, 0x10}
INITIAL_REGISTERS = tuple(range(0x1000, 0x1010))
BUSY_REGISTER = 13
DROPPED_ACK_COUNT = 14
SETPOINT = 15
DROP_ACK_VALUE = 0x10FE


class LocalException(ExceptionResponse):
    """Return a local exception through the server's request hook."""

    async def datastore_update(self, _context, _device_id):
        return self


def restrict_functions(sending: bool, pdu: ModbusPDU) -> ModbusPDU:
    if sending or pdu.function_code in SUPPORTED_FUNCTIONS:
        return pdu
    return LocalException(
        pdu.function_code,
        ExcCodes.ILLEGAL_FUNCTION,
        device_id=pdu.dev_id,
        transaction=pdu.transaction_id,
    )


def proxy_fault_hooks(device):
    """Inject two deterministic OT failures for the proxy smoke test."""
    dropped = 0
    device.setValues(3, DROPPED_ACK_COUNT, [dropped])
    write_echo = pack(">BHH", 6, SETPOINT, DROP_ACK_VALUE)

    def trace_pdu(sending, pdu):
        if not sending and pdu.function_code == 3 and pdu.address == BUSY_REGISTER and pdu.count == 1:
            return LocalException(
                pdu.function_code, ExcCodes.DEVICE_BUSY,
                device_id=pdu.dev_id, transaction=pdu.transaction_id,
            )
        return restrict_functions(sending, pdu)

    def trace_packet(sending, packet):
        nonlocal dropped
        if sending and packet[7:] == write_echo:
            # The response is sent after the datastore applies the write.
            dropped = (dropped + 1) & 0xFFFF
            device.setValues(3, DROPPED_ACK_COUNT, [dropped])
            return b""
        return packet

    return trace_pdu, trace_packet


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--bind", default="127.0.0.1", help="listen address (default: 127.0.0.1)"
    )
    parser.add_argument("--port", type=int, default=502, help="TCP port (default: 502)")
    parser.add_argument("--unit", type=int, default=1, help="Modbus unit ID (default: 1)")
    parser.add_argument(
        "--proxy-faults", action="store_true", help="inject OT failures for the proxy smoke test"
    )
    parser.add_argument(
        "--occupancy", type=int, choices=(0, 1),
        help="set holding register 0 to a synthetic occupancy value for a path test",
    )
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if not 1 <= args.unit <= 247:
        parser.error("--unit must be between 1 and 247")

    # ModbusDeviceContext adds one to the zero-based wire address.
    values = list(INITIAL_REGISTERS)
    if args.occupancy is not None:
        values[0] = args.occupancy
    registers = ModbusSequentialDataBlock(1, values)
    device = ModbusDeviceContext(
        co=ModbusSequentialDataBlock(1, [True, False] * 8),
        di=ModbusSequentialDataBlock(1, [False, True] * 8),
        hr=registers,
        ir=ModbusSequentialDataBlock(1, list(range(0x2000, 0x2010))),
    )
    context = ModbusServerContext(devices={args.unit: device}, single=False)
    trace_pdu, trace_packet = proxy_fault_hooks(device) if args.proxy_faults else (restrict_functions, None)
    StartTcpServer(
        context=context,
        address=(args.bind, args.port),
        trace_pdu=trace_pdu,
        trace_packet=trace_packet,
    )


if __name__ == "__main__":
    main()
