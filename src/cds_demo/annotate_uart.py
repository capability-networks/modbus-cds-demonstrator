"""Annotate gateway UART events with thread metadata or live UTC receipt times."""

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--timestamp", action="store_true",
                        help="stamp each event as it is read from live UART input (UTC)")
    parser.add_argument("report", nargs="?", type=Path, help="linker JSON for the flashed image")
    args = parser.parse_args()
    if not args.report and not args.timestamp:
        parser.error("provide a linker report or use --timestamp for live input")
    threads = json.loads(args.report.read_text())["threads"] if args.report else []
    event = re.compile(r"^ms=\d+ +(?:level=)?(?:DEBUG|INFO|WARN|ERROR) +tid=(\d+)\b")
    for line in sys.stdin:
        match = event.match(line)
        if match:
            metadata = ""
            if args.timestamp:
                received = datetime.now(timezone.utc).isoformat(timespec="microseconds")
                metadata = " host_utc=" + received.replace("+00:00", "Z")
            tid = int(match[1])
            if 1 <= tid <= len(threads):
                thread = threads[tid - 1]
                metadata += (f' base_prio={thread["priority"]}'
                             f' thread={thread["entry_point"]["compartment_name"]}')
            if " level=" in match[0]:
                # Keep the firmware's common fields in their original positions.
                record = line.rstrip("\r\n")
                line = record + metadata + line[len(record):]
            else:
                # Older records may end in an unquoted free-text message.
                line = line[:match.end()] + metadata + line[match.end():]
        print(line, end="", flush=True)


if __name__ == "__main__":
    main()
