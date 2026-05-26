#!/usr/bin/env python3

import argparse
import re
import struct
import subprocess
from pathlib import Path


SYMBOL_NAME_BYTES = 32


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True)
    parser.add_argument("--llvm-readelf", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    symbol_output = subprocess.check_output(
        [args.llvm_readelf, "-sW", args.elf], text=True
    )
    pattern = re.compile(
        r"^\s*\d+:\s+([0-9a-fA-F]+)\s+(\d+)\s+FUNC\s+\S+\s+\S+\s+(\S+)\s+(.+)$"
    )
    entries = []
    seen = set()

    for line in symbol_output.splitlines():
        match = pattern.match(line)
        if not match:
            continue

        value = int(match.group(1), 16)
        size = int(match.group(2), 10)
        index = match.group(3)
        name = match.group(4).strip()

        if not index.isdigit() or size == 0 or not name or name.startswith("$"):
            continue

        key = (value, size, name)
        if key in seen:
            continue
        seen.add(key)
        entries.append((value, size, name))

    entries.sort(key=lambda item: (item[0], item[1], item[2]))

    out = bytearray()
    for value, size, name in entries:
        encoded = name.encode("ascii", "ignore")[: SYMBOL_NAME_BYTES - 1]
        padded = encoded + b"\0" * (SYMBOL_NAME_BYTES - len(encoded))
        out.extend(struct.pack("<II32s", value, size, padded))

    Path(args.out).write_bytes(out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
