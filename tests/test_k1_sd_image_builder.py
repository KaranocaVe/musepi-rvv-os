from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS_DIR = ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

from k1_sd_image_builder.config import (  # noqa: E402
    MIN_ROOTFS_SIZE,
    MiB,
    ROOTFS_OFFSET,
    create_default_layout,
)
from k1_sd_image_builder.gpt import (  # noqa: E402
    LINUX_FS_GUID,
    build_gpt_image,
    extract_partition_entry,
    parse_gpt_header,
    partition_bounds,
    validate_gpt_header_crc,
)
from k1_sd_image_builder.uboot_env import (  # noqa: E402
    merge_uboot_env,
    parse_uboot_env_blob,
    serialize_uboot_env,
)


class UBootEnvTests(unittest.TestCase):
    def test_round_trip_and_override_order(self) -> None:
        base_items = [
            ("bootcmd", "run boot_linux"),
            ("mmc_boot", "run boot_linux"),
            ("foo", "bar"),
        ]
        merged = merge_uboot_env(
            base_items,
            {
                "bootcmd": "run musepi_boot",
                "autoboot": "run musepi_boot",
            },
        )
        blob = serialize_uboot_env(merged, 256)
        parsed_size, parsed_items = parse_uboot_env_blob(blob, source="test-env")
        self.assertEqual(parsed_size, 256)
        self.assertEqual(
            parsed_items,
            [
                ("mmc_boot", "run boot_linux"),
                ("foo", "bar"),
                ("bootcmd", "run musepi_boot"),
                ("autoboot", "run musepi_boot"),
            ],
        )

    def test_oversized_env_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            serialize_uboot_env([("k", "x" * 128)], 32)


class LayoutTests(unittest.TestCase):
    def test_layout_bounds_for_default_image(self) -> None:
        layout = create_default_layout(512 * MiB)
        boot_first, boot_last = partition_bounds(layout, layout.bootfs)
        root_first, root_last = partition_bounds(layout, layout.rootfs)
        self.assertEqual([part.name for part in layout.gpt_partitions[:4]], ["fsbl", "env", "opensbi", "uboot"])
        self.assertEqual(layout.gpt_partitions[4].name, "bootfs")
        self.assertEqual(layout.gpt_partitions[5].name, "rootfs")
        self.assertGreaterEqual(boot_first, layout.first_usable_lba)
        self.assertEqual(root_last, layout.last_usable_lba)
        self.assertGreaterEqual(layout.rootfs.size, MIN_ROOTFS_SIZE)
        self.assertEqual(root_first, ROOTFS_OFFSET // 512)

    def test_layout_rejects_too_small_image(self) -> None:
        too_small = ROOTFS_OFFSET + MIN_ROOTFS_SIZE - 512
        with self.assertRaises(ValueError):
            create_default_layout(too_small)


class GPTTests(unittest.TestCase):
    def test_gpt_headers_crc_and_partition_ranges(self) -> None:
        layout = create_default_layout(512 * MiB)
        gpt = build_gpt_image(layout)
        self.assertTrue(validate_gpt_header_crc(gpt.primary_header))
        self.assertTrue(validate_gpt_header_crc(gpt.backup_header))

        primary_header = parse_gpt_header(gpt.primary_header)
        self.assertEqual(primary_header.current_lba, layout.primary_gpt_lba)
        self.assertEqual(primary_header.backup_lba, layout.last_lba)
        self.assertEqual(primary_header.first_usable_lba, layout.first_usable_lba)
        self.assertEqual(primary_header.last_usable_lba, layout.last_usable_lba)

        for index, partition in enumerate(layout.gpt_partitions):
            entry = extract_partition_entry(gpt.entries, index, layout.partition_entry_size)
            self.assertEqual(entry.type_guid, LINUX_FS_GUID)
            self.assertEqual(entry.name, partition.name)
            self.assertEqual(
                (entry.first_lba, entry.last_lba),
                partition_bounds(layout, partition),
            )


if __name__ == "__main__":
    unittest.main()
