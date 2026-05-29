from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

from .config import (
    BootArtifacts,
    BuildConfig,
    create_default_layout,
    validate_and_resolve_config,
    validate_inputs,
)
from .fs import stage_filesystems
from .gpt import build_gpt_image
from .image import assemble_sd_image, commit_output_dir
from .verify import verify_output


def parse_args() -> BuildConfig:
    parser = argparse.ArgumentParser(
        description="Build a task-specific, directly writable MusePiPro K1 SD image."
    )
    parser.add_argument("--out-dir", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--bin", required=True)
    parser.add_argument("--dtb", required=True)
    parser.add_argument("--env-template", required=True)
    parser.add_argument("--base-env", required=True)
    parser.add_argument("--bootinfo", required=True)
    parser.add_argument("--fsbl", required=True)
    parser.add_argument("--opensbi", required=True)
    parser.add_argument("--uboot", required=True)
    parser.add_argument("--image-size-mb", type=int, default=512)
    parser.add_argument(
        "--mke2fs", default=shutil.which("mke2fs") or "/opt/homebrew/bin/mke2fs"
    )
    args = parser.parse_args()
    return BuildConfig(
        out_dir=Path(args.out_dir),
        elf=Path(args.elf),
        bin=Path(args.bin),
        dtb=Path(args.dtb),
        env_template=Path(args.env_template),
        base_env=Path(args.base_env),
        bootinfo=Path(args.bootinfo),
        fsbl=Path(args.fsbl),
        opensbi=Path(args.opensbi),
        uboot=Path(args.uboot),
        image_size_mb=args.image_size_mb,
        mke2fs=args.mke2fs,
    )


def sha256sum(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_manifest(
    manifest_path: Path,
    final_out_dir: Path,
    config: BuildConfig,
    layout,
    gpt,
    artifacts: BootArtifacts,
) -> None:
    final_image = final_out_dir / "task-k1-sd.img"
    final_bootfs = final_out_dir / "task-k1-bootfs.ext4"
    final_rootfs = final_out_dir / "task-k1-rootfs.ext4"
    final_env_bin = final_out_dir / "task-k1-u-boot-env.bin"

    manifest = {
        "image": str(final_image),
        "image_size_bytes": layout.total_bytes,
        "disk_guid": str(gpt.disk_guid),
        "bootloader_offsets": {
            "bootinfo": 0,
            "fsbl": layout.fsbl.offset,
            "env": layout.env.offset,
            "opensbi": layout.opensbi.offset,
            "uboot": layout.uboot.offset,
        },
        "partitions": {
            "fsbl": {
                "offset": layout.fsbl_part.offset,
                "size": layout.fsbl_part.size,
                "image_size": config.fsbl.stat().st_size,
                "label": layout.fsbl_part.label,
                "guid": str(gpt.partition_guids["fsbl"]),
                "image": str(config.fsbl),
            },
            "env": {
                "offset": layout.env_part.offset,
                "size": layout.env_part.size,
                "image_size": final_env_bin.stat().st_size,
                "label": layout.env_part.label,
                "guid": str(gpt.partition_guids["env"]),
                "image": str(final_env_bin),
            },
            "opensbi": {
                "offset": layout.opensbi_part.offset,
                "size": layout.opensbi_part.size,
                "image_size": config.opensbi.stat().st_size,
                "label": layout.opensbi_part.label,
                "guid": str(gpt.partition_guids["opensbi"]),
                "image": str(config.opensbi),
            },
            "uboot": {
                "offset": layout.uboot_part.offset,
                "size": layout.uboot_part.size,
                "image_size": config.uboot.stat().st_size,
                "label": layout.uboot_part.label,
                "guid": str(gpt.partition_guids["uboot"]),
                "image": str(config.uboot),
            },
            "bootfs": {
                "offset": layout.bootfs.offset,
                "size": layout.bootfs.size,
                "image_size": final_bootfs.stat().st_size,
                "label": layout.bootfs.label,
                "guid": str(gpt.partition_guids["bootfs"]),
                "image": str(final_bootfs),
            },
            "rootfs": {
                "offset": layout.rootfs.offset,
                "size": layout.rootfs.size,
                "image_size": final_rootfs.stat().st_size,
                "label": layout.rootfs.label,
                "guid": str(gpt.partition_guids["rootfs"]),
                "image": str(final_rootfs),
            },
        },
        "artifacts": {
            "env_text": str(final_out_dir / "bootfs-tree" / "env_k1-x.txt"),
            "env_bin": str(final_env_bin),
            "bootfs_tree": str(final_out_dir / "bootfs-tree"),
            "rootfs_tree": str(final_out_dir / "rootfs-tree"),
        },
        "inputs": {
            "elf": str(config.elf),
            "bin": str(config.bin),
            "dtb": str(config.dtb),
            "bootinfo": str(config.bootinfo),
            "fsbl": str(config.fsbl),
            "opensbi": str(config.opensbi),
            "uboot": str(config.uboot),
            "env_template": str(config.env_template),
            "base_env": str(config.base_env),
        },
        "sha256": {
            "sd_image": sha256sum(final_image),
            "bootfs_ext4": sha256sum(final_bootfs),
            "rootfs_ext4": sha256sum(final_rootfs),
            "env_bin": sha256sum(final_env_bin),
        },
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def build(config: BuildConfig) -> Path:
    config = validate_and_resolve_config(config)
    layout = create_default_layout(config.total_bytes)
    validate_inputs(config, layout)

    out_parent = config.out_dir.parent
    out_parent.mkdir(parents=True, exist_ok=True)
    gpt = build_gpt_image(layout)

    with TemporaryDirectory(
        dir=out_parent, prefix=f".{config.out_dir.name}.tmp."
    ) as temp_root:
        stage_out_dir = Path(temp_root) / config.out_dir.name
        stage_out_dir.mkdir()

        artifacts = stage_filesystems(config, layout, stage_out_dir)
        image_path = stage_out_dir / "task-k1-sd.img"
        assemble_sd_image(
            image_path=image_path,
            config=config,
            layout=layout,
            gpt=gpt,
            bootinfo_prefix=config.bootinfo.read_bytes(),
            artifacts=artifacts,
        )
        verify_output(image_path, config, layout, gpt, artifacts)
        commit_output_dir(stage_out_dir, config.out_dir)

    final_artifacts = BootArtifacts(
        env_text=config.out_dir / "bootfs-tree" / "env_k1-x.txt",
        task_env_bin=config.out_dir / "task-k1-u-boot-env.bin",
        bootfs_tree=config.out_dir / "bootfs-tree",
        rootfs_tree=config.out_dir / "rootfs-tree",
        bootfs_image=config.out_dir / "task-k1-bootfs.ext4",
        rootfs_image=config.out_dir / "task-k1-rootfs.ext4",
    )
    write_manifest(
        config.out_dir / "task-k1-sd-manifest.json",
        config.out_dir,
        config,
        layout,
        gpt,
        final_artifacts,
    )
    return config.out_dir


def main() -> None:
    out_dir = build(parse_args())
    print(f"Built task-specific K1 SD image in: {out_dir}")
    print(f"  sd image:   {out_dir / 'task-k1-sd.img'}")
    print(f"  bootfs:     {out_dir / 'task-k1-bootfs.ext4'}")
    print(f"  rootfs:     {out_dir / 'task-k1-rootfs.ext4'}")
    print(f"  u-boot env: {out_dir / 'task-k1-u-boot-env.bin'}")
    print(f"  manifest:   {out_dir / 'task-k1-sd-manifest.json'}")
