#!/usr/bin/env python3
"""Check the compiled default gateway policy without the CHERIoT toolchain."""

from pathlib import Path
import shutil
import subprocess
import tempfile


SOURCE = r"""
#include "policy_decision.h"

int main()
{
    ModbusOperation read{};
    read.kind = ModbusOperationKind::ReadHoldingRegisters;
    read.function = 3;
    read.quantity = 1;
    if (modbus_policy_decide(&read) != ModbusPolicyDecision::Allow)
        return 1;

    ModbusOperation write{};
    write.kind = ModbusOperationKind::WriteSingleRegister;
    write.function = 6;
    write.quantity = 1;
    write.values[0] = 0x1001;
    if (modbus_policy_decide(&write) != ModbusPolicyDecision::Deny)
        return 2;

    ModbusOperation otherRead{};
    otherRead.kind = ModbusOperationKind::ReadInputRegisters;
    otherRead.function = 4;
    otherRead.quantity = 1;
    if (modbus_policy_decide(&otherRead) != ModbusPolicyDecision::Deny)
        return 3;
    ModbusReply reply{};
    reply.values[0] = 7;
    if (modbus_policy_release_reply(&read, &reply) != ModbusPolicyDecision::Allow)
        return 4;
    return 0;
}
"""


def main():
    compiler = shutil.which("clang++") or shutil.which("g++")
    if compiler is None:
        raise SystemExit("A C++ compiler is required")
    cds = Path(__file__).resolve().parents[1] / "cds"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        (work / "compartment.h").write_text('#define __cheri_compartment(name)\n')
        (work / "test.cc").write_text(SOURCE)
        executable = work / "test"
        for defines in ([], ["-DGATEWAY_READ_ONLY"]):
            subprocess.run(
                [compiler, "-std=c++20", *defines, "-I", str(work),
                 "-I", str(cds), str(work / "test.cc"),
                 str(cds / "policy_decision.cc"), "-o", str(executable)],
                check=True,
            )
            subprocess.run([str(executable)], check=True)
    print("PASS default and explicit read-only policies permit holding reads and deny writes")


if __name__ == "__main__":
    main()
