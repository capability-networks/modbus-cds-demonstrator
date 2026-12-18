"""Local handoff between a single inference process and the Modbus server."""

import os
from pathlib import Path
import time


def publish_occupancy(path, occupied):
    """Publish one successful inference, or invalidate the sample with None."""
    path = Path(path)
    if occupied is None:
        try:
            path.unlink()
        except FileNotFoundError:
            pass
        return
    if type(occupied) is not bool:
        raise ValueError("occupied must be True, False or None")
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(b"1\n" if occupied else b"0\n")
    os.replace(temporary, path)


def read_occupancy(path):
    """Return the bit from a fresh snapshot, or None when unavailable."""
    try:
        with path.open("rb") as sample:
            value = sample.read(3)
            age = time.time_ns() - os.fstat(sample.fileno()).st_mtime_ns
    except OSError:
        return None
    if 0 <= age <= 5_000_000_000:
        return {b"0\n": 0, b"1\n": 1}.get(value)
    return None
