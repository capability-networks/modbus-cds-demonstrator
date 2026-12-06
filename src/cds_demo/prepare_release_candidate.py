#!/usr/bin/env python3
"""Package the credential-free Sonata proxy image for provenance checks."""

import argparse
import hashlib
import json
import re
import shutil
from pathlib import Path

TARGET = "modbus_tcp_proxy_demo"
POLICY = "controlled-writes.toml"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def prepare(repo_root: Path, build_dir: Path, output_dir: Path, source_sha: str, image: str) -> None:
    if not re.fullmatch(r"[0-9a-f]{40}", source_sha):
        raise ValueError("source SHA must be a full lowercase Git commit ID")
    if not re.fullmatch(r"ghcr\.io/cheriot-platform/devcontainer@sha256:[0-9a-f]{64}", image):
        raise ValueError("toolchain image must be pinned to its SHA-256 digest")

    snapshot_file = repo_root / "src" / "cds_demo" / "host_compiler_snapshot.txt"
    snapshot = snapshot_file.read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9]{8}T[0-9]{6}Z", snapshot):
        raise ValueError("host compiler snapshot must be a UTC timestamp")

    release_dir = build_dir / "cheriot" / "cheriot" / "release"
    sources = {
        f"{TARGET}.slot1.uf2": release_dir / f"{TARGET}.slot1.uf2",
        f"{TARGET}.json": release_dir / f"{TARGET}.json",
        "board.json": build_dir / "board.json",
        POLICY: repo_root / "src" / "cds_demo" / "policies" / POLICY,
    }
    for name, source in sources.items():
        if source.is_symlink() or not source.is_file() or source.stat().st_size == 0:
            raise ValueError(f"missing, empty, or linked release input: {name}")
    for name in (f"{TARGET}.json", "board.json"):
        with sources[name].open(encoding="utf-8") as stream:
            json.load(stream)

    output_dir.mkdir(parents=True, exist_ok=False)
    for name, source in sources.items():
        shutil.copyfile(source, output_dir / name)

    metadata = {
        "board": "sonata",
        "host_compiler_snapshot": snapshot,
        "policy": POLICY,
        "policy_sha256": sha256(output_dir / POLICY),
        "source_commit": source_sha,
        "target": TARGET,
        "toolchain_image": image,
        "variant": "sonata-modbus-proxy",
    }
    (output_dir / "BUILD-INFO.json").write_text(
        json.dumps(metadata, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    (output_dir / "SHA256SUMS").write_text(
        "".join(f"{sha256(path)}  {path.name}\n" for path in sorted(output_dir.iterdir())),
        encoding="utf-8",
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    parser.add_argument("--source-sha", required=True)
    parser.add_argument("--toolchain-image", required=True)
    args = parser.parse_args()
    prepare(args.repo_root, args.build_dir, args.output_dir, args.source_sha, args.toolchain_image)


if __name__ == "__main__":
    main()
