#!/usr/bin/env python3
"""Run the demonstrator's simulated OT register device over Modbus TCP."""

import argparse
from pathlib import Path
from struct import pack

from occupancy_state import (
    MAX_CONFIDENCE_THRESHOLD,
    publish_confidence_threshold,
    read_confidence_threshold,
    read_occupancy,
)

from pymodbus import pymodbus_apply_logging_config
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


class LiveOccupancyDevice(ModbusDeviceContext):
    def __init__(self, occupancy_path, confidence_threshold_path):
        self.occupancy_path = occupancy_path
        self.confidence_threshold_path = confidence_threshold_path

    def getValues(self, func_code, address, count=1):
        # PyModbus reads the written value back using function code 6 when it
        # builds the acknowledgement for a single-register write.
        if func_code == 6:
            if address == 1 and count == 1:
                return [read_confidence_threshold(self.confidence_threshold_path)]
            return ExcCodes.ILLEGAL_ADDRESS
        if func_code != 3:
            return ExcCodes.ILLEGAL_FUNCTION
        if count == 1 and address == 0:
            value = read_occupancy(self.occupancy_path)
            return ExcCodes.DEVICE_BUSY if value is None else [value]
        if count == 1 and address == 1:
            return [read_confidence_threshold(self.confidence_threshold_path)]
        if count == 2 and address == 0:
            value = read_occupancy(self.occupancy_path)
            return (
                ExcCodes.DEVICE_BUSY
                if value is None
                else [value, read_confidence_threshold(self.confidence_threshold_path)]
            )
        if address < 0 or count < 1:
            return ExcCodes.ILLEGAL_ADDRESS
        return ExcCodes.ILLEGAL_ADDRESS

    def setValues(self, func_code, address, values):
        if func_code != 6:
            return ExcCodes.ILLEGAL_FUNCTION
        if address != 1 or len(values) != 1:
            return ExcCodes.ILLEGAL_ADDRESS
        value = values[0]
        if not 0 <= value <= MAX_CONFIDENCE_THRESHOLD:
            return ExcCodes.ILLEGAL_DATA_VALUE
        publish_confidence_threshold(self.confidence_threshold_path, value)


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
    occupancy = parser.add_mutually_exclusive_group()
    occupancy.add_argument("--occupancy-file", type=Path, help="serve live occupancy from a local sample file")
    parser.add_argument(
        "--confidence-threshold-file", type=Path,
        default=Path("/state/confidence_threshold"),
        help="store the confidence threshold written to holding register 1",
    )
    occupancy.add_argument(
        "--occupancy", type=int,
        help="set the synthetic occupancy register (0..65535, including values the gateway should withhold)",
    )
    parser.add_argument("--debug", action="store_true", help="log Modbus connections and frames")
    args = parser.parse_args()
    if args.debug:
        pymodbus_apply_logging_config("DEBUG")
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if not 1 <= args.unit <= 247:
        parser.error("--unit must be between 1 and 247")

    # ModbusDeviceContext adds one to the zero-based wire address.
    values = list(INITIAL_REGISTERS)
    if args.occupancy is not None:
        if not 0 <= args.occupancy <= 65535:
            parser.error("--occupancy must fit a 16-bit register")
        values[0] = args.occupancy
        values[1] = 600
    registers = ModbusSequentialDataBlock(1, values)
    device = ModbusDeviceContext(
        co=ModbusSequentialDataBlock(1, [True, False] * 8),
        di=ModbusSequentialDataBlock(1, [False, True] * 8),
        hr=registers,
        ir=ModbusSequentialDataBlock(1, list(range(0x2000, 0x2010))),
    )
    if args.occupancy_file is not None:
        if args.proxy_faults:
            parser.error("--proxy-faults is incompatible with --occupancy-file")
        device = LiveOccupancyDevice(
            args.occupancy_file, args.confidence_threshold_file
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
