from __future__ import annotations

import binascii
import struct
import uuid
from dataclasses import dataclass

from .config import ImageLayout, PartitionSpec, SECTOR_SIZE

LINUX_FS_GUID = uuid.UUID("0FC63DAF-8483-4772-8E79-3D69D8477DE4")


@dataclass(frozen=True)
class GPTArtifacts:
    entries: bytes
    primary_header: bytes
    backup_header: bytes
    backup_entry_lba: int
    disk_guid: uuid.UUID
    partition_guids: dict[str, uuid.UUID]


@dataclass(frozen=True)
class ParsedGPTHeader:
    revision: int
    header_size: int
    header_crc32: int
    current_lba: int
    backup_lba: int
    first_usable_lba: int
    last_usable_lba: int
    disk_guid: uuid.UUID
    entry_lba: int
    partition_count: int
    partition_entry_size: int
    entries_crc32: int


@dataclass(frozen=True)
class ParsedPartitionEntry:
    type_guid: uuid.UUID
    unique_guid: uuid.UUID
    first_lba: int
    last_lba: int
    attributes: int
    name: str


def deterministic_uuid(label: str) -> uuid.UUID:
    return uuid.uuid5(uuid.NAMESPACE_DNS, f"musepi-task-k1-sd::{label}")


def pack_partition_entry(
    type_guid: uuid.UUID,
    unique_guid: uuid.UUID,
    first_lba: int,
    last_lba: int,
    name: str,
) -> bytes:
    if last_lba < first_lba:
        raise ValueError(f"invalid GPT partition range for {name}")
    name_utf16 = name.encode("utf-16le")
    if len(name_utf16) > 72:
        raise ValueError(f"partition name too long: {name}")
    return (
        type_guid.bytes_le
        + unique_guid.bytes_le
        + struct.pack("<QQQ", first_lba, last_lba, 0)
        + name_utf16.ljust(72, b"\x00")
    )


def build_protective_mbr(layout: ImageLayout, bootinfo_prefix: bytes) -> bytes:
    if len(bootinfo_prefix) > layout.bootinfo_prefix_bytes:
        raise ValueError(
            f"bootinfo prefix too large: {len(bootinfo_prefix)} > "
            f"{layout.bootinfo_prefix_bytes}"
        )

    sector = bytearray(SECTOR_SIZE)
    sector[: len(bootinfo_prefix)] = bootinfo_prefix

    start_lba = 1
    lba_count = min(layout.total_sectors - 1, 0xFFFFFFFF)
    entry = struct.pack(
        "<B3sB3sII",
        0x00,
        b"\x00\x02\x00",
        0xEE,
        b"\xff\xff\xff",
        start_lba,
        lba_count,
    )
    sector[446 : 446 + 16] = entry
    sector[510:512] = b"\x55\xaa"
    return bytes(sector)


def build_gpt_image(layout: ImageLayout) -> GPTArtifacts:
    disk_guid = deterministic_uuid(f"disk-{layout.total_bytes}")
    partition_guids = {
        part.name: deterministic_uuid(f"{part.name}-{layout.total_bytes}")
        for part in layout.gpt_partitions
    }

    entries = bytearray(layout.partition_array_size)
    for index, partition in enumerate(layout.gpt_partitions):
        start = index * layout.partition_entry_size
        end = start + layout.partition_entry_size
        entries[start:end] = pack_partition_entry(
            LINUX_FS_GUID,
            partition_guids[partition.name],
            layout.partition_first_lba(partition),
            layout.partition_last_lba(partition),
            partition.name,
        )
    entries_crc = binascii.crc32(entries) & 0xFFFFFFFF

    primary_header = bytearray(SECTOR_SIZE)
    struct.pack_into(
        "<8sIIIIQQQQ16sQIII",
        primary_header,
        0,
        b"EFI PART",
        0x00010000,
        92,
        0,
        0,
        layout.primary_gpt_lba,
        layout.last_lba,
        layout.first_usable_lba,
        layout.last_usable_lba,
        disk_guid.bytes_le,
        layout.partition_entry_lba,
        layout.partition_count,
        layout.partition_entry_size,
        entries_crc,
    )
    primary_crc = compute_gpt_header_crc(bytes(primary_header))
    struct.pack_into("<I", primary_header, 16, primary_crc)

    backup_entry_lba = layout.last_lba - layout.partition_array_sectors
    backup_header = bytearray(SECTOR_SIZE)
    struct.pack_into(
        "<8sIIIIQQQQ16sQIII",
        backup_header,
        0,
        b"EFI PART",
        0x00010000,
        92,
        0,
        0,
        layout.last_lba,
        layout.primary_gpt_lba,
        layout.first_usable_lba,
        layout.last_usable_lba,
        disk_guid.bytes_le,
        backup_entry_lba,
        layout.partition_count,
        layout.partition_entry_size,
        entries_crc,
    )
    backup_crc = compute_gpt_header_crc(bytes(backup_header))
    struct.pack_into("<I", backup_header, 16, backup_crc)

    return GPTArtifacts(
        entries=bytes(entries),
        primary_header=bytes(primary_header),
        backup_header=bytes(backup_header),
        backup_entry_lba=backup_entry_lba,
        disk_guid=disk_guid,
        partition_guids=partition_guids,
    )


def compute_gpt_header_crc(header: bytes) -> int:
    header_size = struct.unpack_from("<I", header, 12)[0]
    temp = bytearray(header[:header_size])
    temp[16:20] = b"\x00\x00\x00\x00"
    return binascii.crc32(temp) & 0xFFFFFFFF


def validate_gpt_header_crc(header: bytes) -> bool:
    stored_crc = struct.unpack_from("<I", header, 16)[0]
    return stored_crc == compute_gpt_header_crc(header)


def parse_gpt_header(header: bytes) -> ParsedGPTHeader:
    if len(header) < SECTOR_SIZE:
        raise ValueError("GPT header sector is truncated")
    signature = header[:8]
    if signature != b"EFI PART":
        raise ValueError(f"invalid GPT signature: {signature!r}")
    unpacked = struct.unpack_from("<8sIIIIQQQQ16sQIII", header, 0)
    return ParsedGPTHeader(
        revision=unpacked[1],
        header_size=unpacked[2],
        header_crc32=unpacked[3],
        current_lba=unpacked[5],
        backup_lba=unpacked[6],
        first_usable_lba=unpacked[7],
        last_usable_lba=unpacked[8],
        disk_guid=uuid.UUID(bytes_le=unpacked[9]),
        entry_lba=unpacked[10],
        partition_count=unpacked[11],
        partition_entry_size=unpacked[12],
        entries_crc32=unpacked[13],
    )


def extract_partition_entry(
    entries: bytes, index: int, entry_size: int
) -> ParsedPartitionEntry:
    start = index * entry_size
    end = start + entry_size
    entry = entries[start:end]
    if len(entry) != entry_size:
        raise ValueError(f"partition entry {index} is truncated")
    if entry[:16] == b"\x00" * 16:
        raise ValueError(f"partition entry {index} is empty")
    type_guid = uuid.UUID(bytes_le=entry[:16])
    unique_guid = uuid.UUID(bytes_le=entry[16:32])
    first_lba, last_lba, attributes = struct.unpack_from("<QQQ", entry, 32)
    name = entry[56:128].decode("utf-16le").rstrip("\x00")
    return ParsedPartitionEntry(
        type_guid=type_guid,
        unique_guid=unique_guid,
        first_lba=first_lba,
        last_lba=last_lba,
        attributes=attributes,
        name=name,
    )


def partition_bounds(layout: ImageLayout, partition: PartitionSpec) -> tuple[int, int]:
    return layout.partition_first_lba(partition), layout.partition_last_lba(partition)
