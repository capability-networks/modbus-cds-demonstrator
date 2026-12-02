#!/usr/bin/env python3
"""Run the demonstrator's simulated OT register device over Modbus TCP."""

import argparse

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


class UnsupportedRequest(ExceptionResponse):
    """Return an illegal-function response through the server's request hook."""

    async def datastore_update(self, _context, _device_id):
        return self


def restrict_functions(sending: bool, pdu: ModbusPDU) -> ModbusPDU:
    if sending or pdu.function_code in SUPPORTED_FUNCTIONS:
        return pdu
    return UnsupportedRequest(
        pdu.function_code,
        ExcCodes.ILLEGAL_FUNCTION,
        device_id=pdu.dev_id,
        transaction=pdu.transaction_id,
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--bind", default="127.0.0.1", help="listen address (default: 127.0.0.1)"
    )
    parser.add_argument("--port", type=int, default=502, help="TCP port (default: 502)")
    parser.add_argument("--unit", type=int, default=1, help="Modbus unit ID (default: 1)")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if not 1 <= args.unit <= 247:
        parser.error("--unit must be between 1 and 247")

    # ModbusDeviceContext adds one to the zero-based wire address.
    registers = ModbusSequentialDataBlock(1, list(INITIAL_REGISTERS))
    device = ModbusDeviceContext(
        co=ModbusSequentialDataBlock(1, [True, False] * 8),
        di=ModbusSequentialDataBlock(1, [False, True] * 8),
        hr=registers,
        ir=ModbusSequentialDataBlock(1, list(range(0x2000, 0x2010))),
    )
    context = ModbusServerContext(devices={args.unit: device}, single=False)
    StartTcpServer(
        context=context,
        address=(args.bind, args.port),
        trace_pdu=restrict_functions,
    )


if __name__ == "__main__":
    main()
