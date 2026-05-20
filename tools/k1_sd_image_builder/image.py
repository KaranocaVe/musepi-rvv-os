from __future__ import annotations

import os
import shutil
from pathlib import Path

from .config import BootArtifacts, BuildConfig, ImageLayout, SECTOR_SIZE
from .gpt import GPTArtifacts, build_protective_mbr


def write_segment(dst: Path, src: Path, offset: int) -> None:
    with dst.open("r+b") as out_f, src.open("rb") as in_f:
        out_f.seek(offset)
        shutil.copyfileobj(in_f, out_f, 1024 * 1024)


def write_bytes(dst: Path, data: bytes, offset: int) -> None:
    with dst.open("r+b") as f:
        f.seek(offset)
        f.write(data)


def assemble_sd_image(
    image_path: Path,
    config: BuildConfig,
    layout: ImageLayout,
    gpt: GPTArtifacts,
    bootinfo_prefix: bytes,
    artifacts: BootArtifacts,
) -> None:
    with image_path.open("wb") as image_file:
        image_file.truncate(layout.total_bytes)

    write_bytes(image_path, build_protective_mbr(layout, bootinfo_prefix), 0)
    write_bytes(image_path, gpt.primary_header, layout.primary_gpt_lba * SECTOR_SIZE)
    write_bytes(image_path, gpt.entries, layout.partition_entry_lba * SECTOR_SIZE)
    write_bytes(image_path, gpt.entries, gpt.backup_entry_lba * SECTOR_SIZE)
    write_bytes(image_path, gpt.backup_header, layout.last_lba * SECTOR_SIZE)

    write_segment(image_path, config.fsbl, layout.fsbl.offset)
    write_segment(image_path, artifacts.task_env_bin, layout.env.offset)
    write_segment(image_path, config.opensbi, layout.opensbi.offset)
    write_segment(image_path, config.uboot, layout.uboot.offset)
    write_segment(image_path, artifacts.bootfs_image, layout.bootfs.offset)
    write_segment(image_path, artifacts.rootfs_image, layout.rootfs.offset)


def remove_path(path: Path) -> None:
    if not path.exists():
        return
    if path.is_dir():
        shutil.rmtree(path)
    else:
        path.unlink()


def commit_output_dir(staged_out_dir: Path, final_out_dir: Path) -> None:
    parent = final_out_dir.parent
    parent.mkdir(parents=True, exist_ok=True)
    if final_out_dir.exists() and not final_out_dir.is_dir():
        raise NotADirectoryError(final_out_dir)

    backup_dir = parent / f".{final_out_dir.name}.backup"
    remove_path(backup_dir)

    moved_old = False
    try:
        if final_out_dir.exists():
            os.replace(final_out_dir, backup_dir)
            moved_old = True
        os.replace(staged_out_dir, final_out_dir)
    except Exception:
        if moved_old and backup_dir.exists() and not final_out_dir.exists():
            os.replace(backup_dir, final_out_dir)
        raise
    else:
        remove_path(backup_dir)
