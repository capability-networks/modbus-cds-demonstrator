"""Regression checks against a built Sail or framing linker report."""

import json
import subprocess
import sys
import tempfile
from copy import deepcopy
from pathlib import Path


def check_reports(profile, board, report):
    original = json.loads(report.read_text())
    module = Path(__file__).with_name("firmware_audit.rego")
    violations = "sail_network_violations" if profile == "sail" else "framing_violations"
    query = ('{"allow": data.firmware_audit.%s_allow, '
             '"violations": sort(data.firmware_audit.%s)}' % (profile, violations))

    def check(firmware, expected=None):
        with tempfile.NamedTemporaryFile(mode="w", suffix=".json") as modified:
            json.dump(firmware, modified)
            modified.flush()
            output = subprocess.check_output(
                ["cheriot-audit", "--board", board, "--firmware-report", modified.name,
                 "--module", module, "--query", query], text=True)
        result = json.loads(output)
        assert result["allow"] == (expected is None), result
        if expected:
            assert expected in result["violations"], result

    check(original)
    if profile == "sail":
        owner = "cds_demo"
        cases = [
            ({"kind": "SealedObject", "sealing_type": {"compartment": "OTNetAPI",
              "key": "NetworkConnectionKey"}}, "unexpected socket authority: cds_demo/OTNetAPI/NetworkConnectionKey"),
            ({"kind": "CompartmentExport", "export_symbol": "__export.sealing_type.NetAPI.NetworkBindKey"},
             "network sealing key imported by cds_demo: __export.sealing_type.NetAPI.NetworkBindKey"),
            ({"kind": "MMIO", "start": 0x80301004, "length": 4}, "Ethernet capability imported by cds_demo"),
            ({"kind": "SealedObject", "contents": "02000100",
              "sealing_type": {"compartment": "scheduler", "key": "InterruptKey"}},
             "Ethernet interrupt capability imported by cds_demo"),
        ]
        for item, expected in cases:
            firmware = deepcopy(original)
            firmware["compartments"][owner]["imports"].append(item)
            check(firmware, expected)
    else:
        owner = "modbus_tcp_ingress"
        count_error = "expected one socket authority for " + owner
        for change in ("missing", "duplicate", "wrong_port", "outbound"):
            firmware = deepcopy(original)
            imports = firmware["compartments"][owner]["imports"]
            listener = next(i for i in imports if i.get("sealing_type", {}).get("key") == "NetworkBindKey")
            expected = count_error
            if change == "missing":
                imports.remove(listener)
            elif change == "duplicate":
                imports.append(deepcopy(listener))
            elif change == "wrong_port":
                listener["contents"] = "0000f701 02000000"
                expected = "unexpected socket authority: modbus_tcp_ingress/EnterpriseNetAPI/NetworkBindKey"
            else:
                firmware["compartments"]["shared_ethernet"]["imports"].append({
                    "kind": "SealedObject",
                    "sealing_type": {"compartment": "EnterpriseNetAPI", "key": "NetworkConnectionKey"},
                })
                expected = "unexpected socket authority: shared_ethernet/EnterpriseNetAPI/NetworkConnectionKey"
            check(firmware, expected)


if __name__ == "__main__":
    check_reports(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
