from __future__ import annotations

import os
import shutil
from dataclasses import dataclass, replace
from pathlib import Path

SECTOR_SIZE = 512
KiB = 1024
MiB = 1024 * KiB

BOOTINFO_PREFIX_BYTES = 80
FSBL_OFFSET = 128 * KiB
FSBL_SIZE = 256 * KiB
ENV_OFFSET = 384 * KiB
ENV_SIZE = 64 * KiB
OPENSBI_OFFSET = 448 * KiB
OPENSBI_SIZE = 384 * KiB
UBOOT_OFFSET = 832 * KiB
UBOOT_SIZE = 2 * MiB
BOOTFS_OFFSET = 4 * MiB
BOOTFS_SIZE = 256 * MiB
ROOTFS_OFFSET = 260 * MiB
MIN_ROOTFS_SIZE = 64 * MiB


@dataclass(frozen=True)
class RawSegmentSpec:
    name: str
    offset: int
    max_size: int

    @property
    def end(self) -> int:
        return self.offset + self.max_size


@dataclass(frozen=True)
class PartitionSpec:
    name: str
    label: str | None
    offset: int
    size: int

    @property
    def end(self) -> int:
        return self.offset + self.size


@dataclass(frozen=True)
class ImageLayout:
    total_bytes: int
    bootinfo_prefix_bytes: int
    fsbl: RawSegmentSpec
    env: RawSegmentSpec
    opensbi: RawSegmentSpec
    uboot: RawSegmentSpec
    fsbl_part: PartitionSpec
    env_part: PartitionSpec
    opensbi_part: PartitionSpec
    uboot_part: PartitionSpec
    bootfs: PartitionSpec
    rootfs: PartitionSpec
    primary_gpt_lba: int = 1
    partition_entry_lba: int = 2
    partition_count: int = 128
    partition_entry_size: int = 128

    @property
    def total_sectors(self) -> int:
        return self.total_bytes // SECTOR_SIZE

    @property
    def partition_array_size(self) -> int:
        return self.partition_count * self.partition_entry_size

    @property
    def partition_array_sectors(self) -> int:
        return self.partition_array_size // SECTOR_SIZE

    @property
    def first_usable_lba(self) -> int:
        return self.partition_entry_lba + self.partition_array_sectors

    @property
    def last_lba(self) -> int:
        return self.total_sectors - 1

    @property
    def last_usable_lba(self) -> int:
        return self.total_sectors - 34

    def partition_first_lba(self, partition: PartitionSpec) -> int:
        return partition.offset // SECTOR_SIZE

    def partition_last_lba(self, partition: PartitionSpec) -> int:
        return self.partition_first_lba(partition) + (partition.size // SECTOR_SIZE) - 1

    @property
    def gpt_partitions(self) -> tuple[PartitionSpec, ...]:
        return (
            self.fsbl_part,
            self.env_part,
            self.opensbi_part,
            self.uboot_part,
            self.bootfs,
            self.rootfs,
        )

    def validate(self) -> None:
        if self.total_bytes <= 0 or self.total_bytes % SECTOR_SIZE != 0:
            raise ValueError(
                f"image size must be a positive multiple of {SECTOR_SIZE} bytes"
            )
        if self.bootinfo_prefix_bytes <= 0 or self.bootinfo_prefix_bytes > SECTOR_SIZE:
            raise ValueError("bootinfo prefix must fit inside the first sector")
        if self.partition_array_size % SECTOR_SIZE != 0:
            raise ValueError("GPT partition array must be sector-aligned")
        if self.total_sectors <= self.first_usable_lba + 34:
            raise ValueError("image is too small for the requested GPT layout")

        for segment in [self.fsbl, self.env, self.opensbi, self.uboot]:
            if segment.offset < 0 or segment.max_size <= 0:
                raise ValueError(f"invalid raw segment definition for {segment.name}")

        for partition in self.gpt_partitions:
            if partition.offset % SECTOR_SIZE != 0 or partition.size % SECTOR_SIZE != 0:
                raise ValueError(f"partition {partition.name} must be sector-aligned")
            if partition.size <= 0:
                raise ValueError(f"partition {partition.name} must be non-empty")

        ordered_partitions = sorted(self.gpt_partitions, key=lambda part: part.offset)
        for previous, current in zip(ordered_partitions, ordered_partitions[1:]):
            if previous.end > current.offset:
                raise ValueError(
                    f"partition {previous.name} overlaps the {current.name} partition"
                )

        if (
            self.fsbl.offset != self.fsbl_part.offset
            or self.fsbl.max_size > self.fsbl_part.size
        ):
            raise ValueError("FSBL raw layout does not match the fsbl GPT partition")
        if (
            self.env.offset != self.env_part.offset
            or self.env.max_size > self.env_part.size
        ):
            raise ValueError("env raw layout does not match the env GPT partition")
        if (
            self.opensbi.offset != self.opensbi_part.offset
            or self.opensbi.max_size > self.opensbi_part.size
        ):
            raise ValueError(
                "OpenSBI raw layout does not match the opensbi GPT partition"
            )
        if (
            self.uboot.offset != self.uboot_part.offset
            or self.uboot.max_size > self.uboot_part.size
        ):
            raise ValueError("U-Boot raw layout does not match the uboot GPT partition")

        if self.rootfs.size < MIN_ROOTFS_SIZE:
            raise ValueError("rootfs partition is too small")
        if self.rootfs.end > self.total_bytes:
            raise ValueError("rootfs partition exceeds image size")

        for partition in self.gpt_partitions:
            first_lba = self.partition_first_lba(partition)
            last_lba = self.partition_last_lba(partition)
            if first_lba < self.first_usable_lba:
                raise ValueError(
                    f"partition {partition.name} starts before first usable LBA"
                )
            if last_lba > self.last_usable_lba:
                raise ValueError(f"partition {partition.name} exceeds last usable LBA")


@dataclass(frozen=True)
class BuildConfig:
    out_dir: Path
    elf: Path
    bin: Path
    dtb: Path
    env_template: Path
    base_env: Path
    bootinfo: Path
    fsbl: Path
    opensbi: Path
    uboot: Path
    image_size_mb: int
    mke2fs: str

    @property
    def total_bytes(self) -> int:
        return self.image_size_mb * MiB


@dataclass(frozen=True)
class BootArtifacts:
    env_text: Path
    task_env_bin: Path
    bootfs_tree: Path
    rootfs_tree: Path
    bootfs_image: Path
    rootfs_image: Path


def compute_rootfs_size(total_bytes: int, rootfs_offset: int = ROOTFS_OFFSET) -> int:
    if total_bytes % SECTOR_SIZE != 0:
        raise ValueError("image size must be sector-aligned")
    total_sectors = total_bytes // SECTOR_SIZE
    last_usable_lba = total_sectors - 34
    rootfs_first_lba = rootfs_offset // SECTOR_SIZE
    if last_usable_lba < rootfs_first_lba:
        raise ValueError("image leaves no room for the rootfs partition")
    return (last_usable_lba - rootfs_first_lba + 1) * SECTOR_SIZE


def create_default_layout(total_bytes: int) -> ImageLayout:
    layout = ImageLayout(
        total_bytes=total_bytes,
        bootinfo_prefix_bytes=BOOTINFO_PREFIX_BYTES,
        fsbl=RawSegmentSpec("fsbl", FSBL_OFFSET, FSBL_SIZE),
        env=RawSegmentSpec("env", ENV_OFFSET, ENV_SIZE),
        opensbi=RawSegmentSpec("opensbi", OPENSBI_OFFSET, OPENSBI_SIZE),
        uboot=RawSegmentSpec("uboot", UBOOT_OFFSET, UBOOT_SIZE),
        fsbl_part=PartitionSpec("fsbl", None, FSBL_OFFSET, FSBL_SIZE),
        env_part=PartitionSpec("env", None, ENV_OFFSET, ENV_SIZE),
        opensbi_part=PartitionSpec("opensbi", None, OPENSBI_OFFSET, OPENSBI_SIZE),
        uboot_part=PartitionSpec("uboot", None, UBOOT_OFFSET, UBOOT_SIZE),
        bootfs=PartitionSpec("bootfs", "boot", BOOTFS_OFFSET, BOOTFS_SIZE),
        rootfs=PartitionSpec(
            "rootfs",
            "root",
            ROOTFS_OFFSET,
            compute_rootfs_size(total_bytes),
        ),
    )
    layout.validate()
    return layout


def validate_and_resolve_config(config: BuildConfig) -> BuildConfig:
    resolved = replace(
        config,
        out_dir=config.out_dir.expanduser().resolve(),
        elf=config.elf.expanduser().resolve(),
        bin=config.bin.expanduser().resolve(),
        dtb=config.dtb.expanduser().resolve(),
        env_template=config.env_template.expanduser().resolve(),
        base_env=config.base_env.expanduser().resolve(),
        bootinfo=config.bootinfo.expanduser().resolve(),
        fsbl=config.fsbl.expanduser().resolve(),
        opensbi=config.opensbi.expanduser().resolve(),
        uboot=config.uboot.expanduser().resolve(),
    )
    if resolved.image_size_mb <= 0:
        raise ValueError("image-size-mb must be positive")

    for path in [
        resolved.elf,
        resolved.bin,
        resolved.dtb,
        resolved.env_template,
        resolved.base_env,
        resolved.bootinfo,
        resolved.fsbl,
        resolved.opensbi,
        resolved.uboot,
    ]:
        if not path.is_file():
            raise FileNotFoundError(path)

    mke2fs = shutil.which(resolved.mke2fs)
    if mke2fs is None:
        candidate = Path(resolved.mke2fs).expanduser()
        if not candidate.is_file() or not os.access(candidate, os.X_OK):
            raise FileNotFoundError(
                f"mke2fs not found or not executable: {resolved.mke2fs}"
            )
        mke2fs = str(candidate.resolve())

    return replace(resolved, mke2fs=mke2fs)


def ensure_file_size(path: Path, limit: int, label: str) -> None:
    size = path.stat().st_size
    if size > limit:
        raise ValueError(f"{label} is too large: {size} > {limit}")


def validate_inputs(config: BuildConfig, layout: ImageLayout) -> None:
    bootinfo_size = config.bootinfo.stat().st_size
    if bootinfo_size != layout.bootinfo_prefix_bytes:
        raise ValueError(
            f"expected {config.bootinfo} to be {layout.bootinfo_prefix_bytes} bytes, "
            f"got {bootinfo_size}"
        )
    ensure_file_size(config.fsbl, layout.fsbl.max_size, "FSBL")
    ensure_file_size(config.base_env, layout.env.max_size, "base U-Boot env")
    ensure_file_size(config.opensbi, layout.opensbi.max_size, "OpenSBI")
    ensure_file_size(config.uboot, layout.uboot.max_size, "U-Boot")
