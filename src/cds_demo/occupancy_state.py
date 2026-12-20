"""Local handoff between a single inference process and the Modbus server."""

import os
from pathlib import Path
import time

DEFAULT_CONFIDENCE_THRESHOLD = 500
MAX_CONFIDENCE_THRESHOLD = 1000


def _publish(path, value):
    path = Path(path)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(value)
    os.replace(temporary, path)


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
    _publish(path, b"1\n" if occupied else b"0\n")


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


def read_confidence_threshold(path):
    """Return the configured minimum detection confidence in thousandths."""
    try:
        value = int(Path(path).read_text(encoding="ascii").strip())
    except (OSError, UnicodeError, ValueError):
        return DEFAULT_CONFIDENCE_THRESHOLD
    if 0 <= value <= MAX_CONFIDENCE_THRESHOLD:
        return value
    return DEFAULT_CONFIDENCE_THRESHOLD


def publish_confidence_threshold(path, value):
    """Atomically publish a validated confidence threshold in thousandths."""
    if type(value) is not int or not 0 <= value <= MAX_CONFIDENCE_THRESHOLD:
        raise ValueError("confidence threshold must be an integer from 0 to 1000")
    _publish(path, f"{value}\n".encode("ascii"))
