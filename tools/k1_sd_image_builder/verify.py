from __future__ import annotations

import binascii
from pathlib import Path

from .config import BootArtifacts, BuildConfig, ImageLayout, SECTOR_SIZE
from .gpt import (
    GPTArtifacts,
    LINUX_FS_GUID,
    extract_partition_entry,
    parse_gpt_header,
    partition_bounds,
    validate_gpt_header_crc,
)
from .uboot_env import parse_uboot_env_blob

EXT4_MAGIC_OFFSET = 1024 + 56
EXT4_MAGIC = b"\x53\xef"


def read_at(path: Path, offset: int, size: int) -> bytes:
    with path.open("rb") as f:
        f.seek(offset)
        data = f.read(size)
    if len(data) != size:
        raise ValueError(
            f"short read from {path} at offset {offset}: {len(data)} != {size}"
        )
    return data


def verify_segment_bytes(
    image_path: Path, source_path: Path, offset: int, label: str
) -> None:
    chunk_size = 4 * 1024 * 1024
    remaining = source_path.stat().st_size
    with image_path.open("rb") as image_file, source_path.open("rb") as source_file:
        image_file.seek(offset)
        while remaining > 0:
            size = min(chunk_size, remaining)
            image_chunk = image_file.read(size)
            source_chunk = source_file.read(size)
            if image_chunk != source_chunk:
                raise ValueError(
                    f"{label} bytes do not match the assembled image at offset {offset}"
                )
            remaining -= size


def verify_ext4_magic(image_path: Path, offset: int, label: str) -> None:
    magic = read_at(image_path, offset + EXT4_MAGIC_OFFSET, len(EXT4_MAGIC))
    if magic != EXT4_MAGIC:
        raise ValueError(
            f"{label} ext4 magic mismatch: expected {EXT4_MAGIC!r}, got {magic!r}"
        )


def verify_gpt(image_path: Path, layout: ImageLayout, gpt: GPTArtifacts) -> None:
    primary_header_raw = read_at(
        image_path, layout.primary_gpt_lba * SECTOR_SIZE, SECTOR_SIZE
    )
    backup_header_raw = read_at(image_path, layout.last_lba * SECTOR_SIZE, SECTOR_SIZE)
    if not validate_gpt_header_crc(primary_header_raw):
        raise ValueError("primary GPT header CRC mismatch")
    if not validate_gpt_header_crc(backup_header_raw):
        raise ValueError("backup GPT header CRC mismatch")

    primary_header = parse_gpt_header(primary_header_raw)
    backup_header = parse_gpt_header(backup_header_raw)

    if primary_header.current_lba != layout.primary_gpt_lba:
        raise ValueError("primary GPT current LBA mismatch")
    if primary_header.backup_lba != layout.last_lba:
        raise ValueError("primary GPT backup LBA mismatch")
    if primary_header.first_usable_lba != layout.first_usable_lba:
        raise ValueError("primary GPT first usable LBA mismatch")
    if primary_header.last_usable_lba != layout.last_usable_lba:
        raise ValueError("primary GPT last usable LBA mismatch")
    if primary_header.entry_lba != layout.partition_entry_lba:
        raise ValueError("primary GPT partition-entry LBA mismatch")
    if primary_header.partition_count != layout.partition_count:
        raise ValueError("primary GPT partition count mismatch")
    if primary_header.partition_entry_size != layout.partition_entry_size:
        raise ValueError("primary GPT partition-entry size mismatch")
    if primary_header.disk_guid != gpt.disk_guid:
        raise ValueError("primary GPT disk GUID mismatch")

    if backup_header.current_lba != layout.last_lba:
        raise ValueError("backup GPT current LBA mismatch")
    if backup_header.backup_lba != layout.primary_gpt_lba:
        raise ValueError("backup GPT backup LBA mismatch")
    if backup_header.entry_lba != gpt.backup_entry_lba:
        raise ValueError("backup GPT partition-entry LBA mismatch")
    if backup_header.disk_guid != gpt.disk_guid:
        raise ValueError("backup GPT disk GUID mismatch")

    primary_entries = read_at(
        image_path,
        layout.partition_entry_lba * SECTOR_SIZE,
        layout.partition_array_size,
    )
    backup_entries = read_at(
        image_path, gpt.backup_entry_lba * SECTOR_SIZE, layout.partition_array_size
    )
    if backup_entries != primary_entries:
        raise ValueError("backup GPT entries differ from primary GPT entries")
    entries_crc = binascii.crc32(primary_entries) & 0xFFFFFFFF
    if primary_header.entries_crc32 != entries_crc:
        raise ValueError("primary GPT entry-array CRC mismatch")
    if backup_header.entries_crc32 != entries_crc:
        raise ValueError("backup GPT entry-array CRC mismatch")

    expected = {
        partition.name: partition_bounds(layout, partition)
        for partition in layout.gpt_partitions
    }
    for index, partition in enumerate(layout.gpt_partitions):
        entry = extract_partition_entry(
            primary_entries, index, layout.partition_entry_size
        )
        name = partition.name
        if entry.type_guid != LINUX_FS_GUID:
            raise ValueError(f"{name} GPT type GUID mismatch")
        if entry.unique_guid != gpt.partition_guids[name]:
            raise ValueError(f"{name} GPT unique GUID mismatch")
        expected_first, expected_last = expected[name]
        if (entry.first_lba, entry.last_lba) != (expected_first, expected_last):
            raise ValueError(f"{name} GPT LBA range mismatch")
        if entry.name != name:
            raise ValueError(f"{name} GPT partition name mismatch")


def verify_output(
    image_path: Path,
    config: BuildConfig,
    layout: ImageLayout,
    gpt: GPTArtifacts,
    artifacts: BootArtifacts,
) -> None:
    if image_path.stat().st_size != layout.total_bytes:
        raise ValueError("assembled image size does not match the configured layout")
    if artifacts.bootfs_image.stat().st_size != layout.bootfs.size:
        raise ValueError("bootfs image size does not match its partition size")
    if artifacts.rootfs_image.stat().st_size > layout.rootfs.size:
        raise ValueError("rootfs image exceeds its partition size")

    verify_segment_bytes(image_path, config.bootinfo, 0, "bootinfo prefix")
    verify_segment_bytes(image_path, config.fsbl, layout.fsbl.offset, "FSBL")
    verify_segment_bytes(
        image_path, artifacts.task_env_bin, layout.env.offset, "U-Boot env"
    )
    verify_segment_bytes(image_path, config.opensbi, layout.opensbi.offset, "OpenSBI")
    verify_segment_bytes(image_path, config.uboot, layout.uboot.offset, "U-Boot")
    verify_segment_bytes(
        image_path, artifacts.bootfs_image, layout.bootfs.offset, "bootfs"
    )
    verify_segment_bytes(
        image_path, artifacts.rootfs_image, layout.rootfs.offset, "rootfs"
    )

    env_blob = read_at(
        image_path, layout.env.offset, artifacts.task_env_bin.stat().st_size
    )
    if env_blob != artifacts.task_env_bin.read_bytes():
        raise ValueError("serialized U-Boot env does not match the assembled image")
    parse_uboot_env_blob(env_blob, source=f"{image_path}:{layout.env.offset}")

    verify_gpt(image_path, layout, gpt)
    verify_ext4_magic(image_path, layout.bootfs.offset, "bootfs")
    verify_ext4_magic(image_path, layout.rootfs.offset, "rootfs")
