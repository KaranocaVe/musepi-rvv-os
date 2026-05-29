from __future__ import annotations

import subprocess
from pathlib import Path
from typing import Sequence

from .config import BootArtifacts, BuildConfig, ImageLayout, KiB
from .uboot_env import (
    merge_uboot_env,
    parse_text_env,
    parse_uboot_env,
    serialize_uboot_env,
)


def run_command(cmd: Sequence[str], *, desc: str) -> None:
    result = subprocess.run(cmd, text=True, capture_output=True)
    if result.returncode == 0:
        return
    details = "\n".join(
        [
            f"{desc} failed with exit code {result.returncode}",
            f"command: {' '.join(cmd)}",
            f"stdout:\n{result.stdout.rstrip()}",
            f"stderr:\n{result.stderr.rstrip()}",
        ]
    )
    raise RuntimeError(details)


def build_ext4_image(
    tree_dir: Path, image_path: Path, label: str, byte_size: int, mke2fs: str
) -> int:
    build_size = byte_size - (byte_size % KiB)
    if build_size <= 0:
        raise ValueError(f"{image_path} size must be positive, got {byte_size}")
    blocks = build_size // KiB
    run_command(
        [
            mke2fs,
            "-t",
            "ext4",
            "-F",
            "-m",
            "0",
            "-L",
            label,
            "-d",
            str(tree_dir),
            str(image_path),
            str(blocks),
        ],
        desc=f"build ext4 image {image_path.name}",
    )
    return build_size


def stage_filesystems(
    config: BuildConfig, layout: ImageLayout, work_dir: Path
) -> BootArtifacts:
    bootfs_tree = work_dir / "bootfs-tree"
    rootfs_tree = work_dir / "rootfs-tree"
    bootfs_tree.mkdir(parents=True)
    rootfs_tree.mkdir(parents=True)

    (bootfs_tree / "musepi").mkdir()
    (bootfs_tree / "spacemit" / "musepi").mkdir(parents=True)
    (bootfs_tree / "musepi" / "os.elf").write_bytes(config.elf.read_bytes())
    (bootfs_tree / "musepi" / "os.bin").write_bytes(config.bin.read_bytes())
    (bootfs_tree / "spacemit" / "musepi" / "k1-x_MUSE-Pi-Pro.dtb").write_bytes(
        config.dtb.read_bytes()
    )
    env_text = config.env_template.read_text(encoding="ascii")
    env_text_path = bootfs_tree / "env_k1-x.txt"
    env_text_path.write_text(env_text, encoding="ascii")
    (bootfs_tree / "README.musepi-task-sd.txt").write_text(
        "\n".join(
            [
                "MusePiOS task-specific SD bootfs",
                "",
                "This image boots directly into task/out/k1/os.elf via U-Boot bootelf.",
                "Files of interest:",
                "  - env_k1-x.txt",
                "  - musepi/os.elf",
                "  - musepi/os.bin",
                "  - spacemit/musepi/k1-x_MUSE-Pi-Pro.dtb",
                "",
            ]
        ),
        encoding="ascii",
    )

    (rootfs_tree / "README.musepi-rootfs.txt").write_text(
        "\n".join(
            [
                "Placeholder rootfs for the MusePiOS task SD image.",
                "",
                "The current boot path is U-Boot -> MusePiOS ELF.",
                "This partition is kept only to preserve the K1 boot/root GPT layout.",
                "",
            ]
        ),
        encoding="ascii",
    )

    bootfs_image = work_dir / "task-k1-bootfs.ext4"
    rootfs_image = work_dir / "task-k1-rootfs.ext4"
    build_ext4_image(
        bootfs_tree,
        bootfs_image,
        layout.bootfs.label,
        layout.bootfs.size,
        config.mke2fs,
    )
    build_ext4_image(
        rootfs_tree,
        rootfs_image,
        layout.rootfs.label,
        layout.rootfs.size,
        config.mke2fs,
    )

    base_env_size, base_env_items = parse_uboot_env(config.base_env)
    env_overrides = parse_text_env(config.env_template)
    merged_env_items = merge_uboot_env(base_env_items, env_overrides)
    task_env_bin = work_dir / "task-k1-u-boot-env.bin"
    task_env_bin.write_bytes(serialize_uboot_env(merged_env_items, base_env_size))

    return BootArtifacts(
        env_text=env_text_path,
        task_env_bin=task_env_bin,
        bootfs_tree=bootfs_tree,
        rootfs_tree=rootfs_tree,
        bootfs_image=bootfs_image,
        rootfs_image=rootfs_image,
    )
