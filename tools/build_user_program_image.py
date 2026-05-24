#!/usr/bin/env python3

import argparse
import re
import struct
import subprocess
from pathlib import Path


MAGIC = 0x4D505047
VERSION = 1


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf", required=True)
    parser.add_argument("--text-bin", required=True)
    parser.add_argument("--llvm-readelf", required=True)
    parser.add_argument("--flags", default="0", type=lambda x: int(x, 0))
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    text = Path(args.text_bin).read_bytes() if Path(args.text_bin).exists() else b""
    payload = text
    section_output = subprocess.check_output(
        [args.llvm_readelf, "-S", args.elf], text=True
    )
    symbol_output = subprocess.check_output(
        [args.llvm_readelf, "-s", args.elf], text=True
    )

    bss_match = re.search(
        r"\[\s*\d+\]\s+\.bss\s+\S+\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)",
        section_output,
    )
    if not bss_match:
        raise SystemExit("missing .bss section metadata")
    bss_addr = int(bss_match.group(1), 16)
    bss_size = int(bss_match.group(2), 16)

    entry_match = re.search(
        r"\s([0-9a-fA-F]+)\s+\d+\s+FUNC\s+GLOBAL\s+\S+\s+\S+\s+_start$",
        symbol_output,
        re.MULTILINE,
    )
    if not entry_match:
        raise SystemExit("missing _start symbol")
    entry_offset = int(entry_match.group(1), 16)
    memory_size = bss_addr + bss_size

    header = struct.pack(
        "<IHHIIIII",
        MAGIC,
        VERSION,
        args.flags & 0xFFFF,
        entry_offset,
        len(payload),
        memory_size,
        0,
        0,
    )
    Path(args.out).write_bytes(header + payload)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
