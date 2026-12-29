"""Build both policies and exercise the gateway reply path across the C++/Rust boundary."""

import os
from pathlib import Path
import subprocess
import tempfile


def main():
    demo = Path(__file__).resolve().parent
    cds = demo.parent / "cds"
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for profile in ("occupancy", "read-only"):
            env = dict(os.environ, CDS_GATEWAY_POLICY=str(demo / "policies" / f"{profile}.toml"))
            subprocess.run([
                "cargo", "build", "--release", "--locked", "--manifest-path",
                cds / "policy_table/Cargo.toml", "--target-dir", work,
            ], env=env, check=True)
            executable = work / "reply-test"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++20", "-DGATEWAY_POLICY_TABLE",
                "-I", cds / "proofs/enforcement/shim", "-I", cds, "-I", demo.parent / "modbus",
                "-I", demo.parents[1] / "third_party/github.com/stephane/libmodbus/src",
                demo / "reply_release_host_test.cc", cds / "policy_decision.cc",
                cds / "policy_enforcement.cc", cds / "modbus_egress.cc",
                work / "release/libmodbus_policy_table.a", "-o", executable,
            ], check=True)
            subprocess.run([executable, profile], check=True)
            print(f"PASS {profile} reply policy")


if __name__ == "__main__":
    main()
