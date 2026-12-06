#!/usr/bin/env python3
"""Checks for the credential-free firmware candidate package."""

import json
import subprocess
import tempfile
import unittest
from pathlib import Path

from prepare_release_candidate import prepare, sha256

SOURCE_SHA = "a" * 40
IMAGE = "ghcr.io/cheriot-platform/devcontainer@sha256:" + "b" * 64
SNAPSHOT = "20261130T000000Z"


class CandidatePackageTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.build = self.root / "build"
        release = self.build / "cheriot" / "cheriot" / "release"
        release.mkdir(parents=True)
        (release / "modbus_tcp_proxy_demo.slot1.uf2").write_bytes(b"firmware")
        (release / "modbus_tcp_proxy_demo.json").write_text("{}")
        (self.build / "board.json").write_text("{}")
        policy_dir = self.root / "src" / "cds_demo" / "policies"
        policy_dir.mkdir(parents=True)
        (policy_dir / "controlled-writes.toml").write_text('default = "deny"\n')
        (self.root / "src" / "cds_demo" / "host_compiler_snapshot.txt").write_text(
            SNAPSHOT + "\n"
        )

    def test_package_contains_only_proxy_inputs_and_verifiable_hashes(self) -> None:
        (self.build / "key.pem").write_text("private key")
        (self.build / "credentials.h").write_text("private header")
        output = self.root / "candidate"
        prepare(self.root, self.build, output, SOURCE_SHA, IMAGE)

        self.assertEqual(
            {path.name for path in output.iterdir()},
            {
                "modbus_tcp_proxy_demo.slot1.uf2",
                "modbus_tcp_proxy_demo.json",
                "board.json",
                "controlled-writes.toml",
                "BUILD-INFO.json",
                "SHA256SUMS",
            },
        )
        metadata = json.loads((output / "BUILD-INFO.json").read_text())
        self.assertEqual(metadata["source_commit"], SOURCE_SHA)
        self.assertEqual(metadata["host_compiler_snapshot"], SNAPSHOT)
        self.assertEqual(metadata["policy_sha256"], sha256(output / "controlled-writes.toml"))
        subprocess.run(["sha256sum", "--check", "SHA256SUMS"], cwd=output, check=True, capture_output=True)
        (output / "modbus_tcp_proxy_demo.slot1.uf2").write_bytes(b"changed firmware")
        result = subprocess.run(["sha256sum", "--check", "SHA256SUMS"], cwd=output, capture_output=True)
        self.assertNotEqual(result.returncode, 0)

    def test_missing_firmware_fails_before_creating_package(self) -> None:
        (self.build / "cheriot" / "cheriot" / "release" / "modbus_tcp_proxy_demo.slot1.uf2").unlink()
        output = self.root / "candidate"
        with self.assertRaisesRegex(ValueError, "missing, empty, or linked release input"):
            prepare(self.root, self.build, output, SOURCE_SHA, IMAGE)
        self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
