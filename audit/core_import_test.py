"""Check core-compartment library and RTOS import diagnostics against a built HTTPS or proxy report."""

import json
import subprocess
import sys
import tempfile
from pathlib import Path


def main(board, report):
    firmware = json.loads(report.read_text())
    compartments = firmware["compartments"]

    def text_file(name):
        return next(section["file"] for section in compartments[name]["code"]["inputs"]
                    if section["section_name"] == ".text")

    # Each real provider below is allowed elsewhere, but not for this owner.
    cases = [
        ("modbus_parser", text_file("locks")),
        ("policy_enforcement", text_file("locks")),
        ("policy_decision", text_file("freestanding")),
        ("modbus_egress", text_file("locks")),
        ("modbus_egress", text_file("debug")),
        ("modbus_parser", "other/build/freestanding.library"),
        ("modbus_parser", None),
        ("modbus_egress", 42),
    ]
    if "https_ingress" in compartments:
        cases.extend([
            ("https_ingress", text_file("locks")),
            ("https_ingress", text_file("debug")),
            ("https_ingress", "other/build/stdio.library"),
            ("https_ingress", None),
        ])
        allow_rule = "external_allow"
    else:
        allow_rule = "proxy_allow"
    expected = set()
    for owner, provider in cases:
        original = next(entry for entry in compartments[owner]["imports"]
                        if entry["kind"] == "LibraryFunction")
        extra = original.copy()
        if provider is None:
            del extra["provided_by"]
        else:
            extra["provided_by"] = provider
        compartments[owner]["imports"].append(extra)
        label = provider if isinstance(provider, str) else "<missing or invalid>"
        expected.add(f"unexpected library provider for {owner}: {label}")

    # Copy real RTOS imports to core compartments that lack that authority.
    def service_import(service, function):
        return next(entry for compartment in compartments.values()
                    for entry in compartment.get("imports", [])
                    if entry.get("kind") == "CompartmentExport"
                    and entry.get("compartment_name") == service
                    and entry.get("function", "").split("(")[0] == function)

    for owner in ("modbus_parser", "policy_enforcement", "modbus_egress", "policy_decision"):
        scheduler_call = "futex_wake" if owner == "policy_decision" else "thread_sleep"
        for service, function in (("scheduler", scheduler_call), ("allocator", "heap_free")):
            compartments[owner]["imports"].append(service_import(service, function))
            edge = json.dumps([owner, service, function])
            expected.add(f"unexpected gateway call: {edge}")

    audit_dir = Path(__file__).parent
    with tempfile.NamedTemporaryFile(mode="w", suffix=".json") as modified:
        json.dump(firmware, modified)
        modified.flush()
        result = json.loads(subprocess.check_output([
            "cheriot-audit", "--board", board, "--firmware-report", modified.name,
            "--module", audit_dir / "firmware_audit.rego",
            "--module", audit_dir / "profiles/ci.rego",
            "--query", f'{{"allow": data.firmware_audit.{allow_rule}, '
                       '"violations": sort(data.firmware_audit.violations)}',
        ], text=True))
    assert result["allow"] is False and set(result["violations"]) == expected, result


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
