from __future__ import annotations

import struct
import zlib
from pathlib import Path


def parse_text_env(path: Path) -> dict[str, str]:
    env: dict[str, str] = {}
    for raw_line in path.read_text(encoding="ascii").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep:
            raise ValueError(f"invalid env line in {path}: {raw_line!r}")
        env[key] = value
    return env


def parse_uboot_env_blob(
    raw: bytes, *, source: str = "<memory>"
) -> tuple[int, list[tuple[str, str]]]:
    if len(raw) < 8:
        raise ValueError(f"{source} is too small to be a U-Boot env blob")

    expected_crc = struct.unpack("<I", raw[:4])[0]
    payload = raw[4:]
    actual_crc = zlib.crc32(payload) & 0xFFFFFFFF
    if expected_crc != actual_crc:
        raise ValueError(
            f"{source} CRC mismatch: file={expected_crc:#x} calc={actual_crc:#x}"
        )

    end = payload.find(b"\x00\x00")
    if end == -1:
        end = len(payload.rstrip(b"\x00"))

    items: list[tuple[str, str]] = []
    for entry in payload[:end].split(b"\x00"):
        if not entry:
            continue
        key, sep, value = entry.decode("ascii").partition("=")
        if not sep:
            raise ValueError(f"invalid U-Boot env entry in {source}: {entry!r}")
        items.append((key, value))
    return len(raw), items


def parse_uboot_env(path: Path) -> tuple[int, list[tuple[str, str]]]:
    return parse_uboot_env_blob(path.read_bytes(), source=str(path))


def merge_uboot_env(
    base_items: list[tuple[str, str]], overrides: dict[str, str]
) -> list[tuple[str, str]]:
    filtered = [(key, value) for (key, value) in base_items if key not in overrides]
    filtered.extend(overrides.items())
    return filtered


def serialize_uboot_env(items: list[tuple[str, str]], size: int) -> bytes:
    body = bytearray()
    for key, value in items:
        body.extend(f"{key}={value}".encode("ascii"))
        body.append(0)
    body.append(0)

    payload_size = size - 4
    if len(body) > payload_size:
        raise ValueError(
            f"serialized U-Boot env is too large: {len(body)} > {payload_size}"
        )
    payload = bytes(body).ljust(payload_size, b"\x00")
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    return struct.pack("<I", crc) + payload
