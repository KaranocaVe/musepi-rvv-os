from __future__ import annotations

import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PROJECT_ROOT = ROOT.parent
SCRIPTS_DIR = ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

from qemu_task_validator import ValidationError, validate_log_text  # noqa: E402


class QemuTaskValidatorTests(unittest.TestCase):
    def test_validate_log_text_accepts_real_evidence(self) -> None:
        log_path = PROJECT_ROOT / ".omo" / "evidence" / "task-2-final-run1.log"
        summary = validate_log_text(log_path.read_text(encoding="utf-8"))

        self.assertEqual(summary.ready["mode"], "benchmark")
        self.assertEqual(summary.ready["rvv"], "on")
        self.assertEqual(summary.policy["policy"], "baseline")
        self.assertEqual(summary.policy["foreground_guard"], "ok")
        self.assertEqual(summary.stats["variant"], "baseline")
        self.assertEqual(summary.stats["result"], "ok")

    def test_validate_log_text_rejects_missing_policy_field(self) -> None:
        fake_log = "\n".join(
            [
                "firstos-rvv ready profile=qemu-k1-aligned-int harts=8 rvv=on mode=benchmark",
                "policy=baseline total_switches=17 scheduler_cycles=824000 foreground_guard=ok",
                "kernel=stats-probe variant=baseline cycles=100 context_switches=7 vector_saves=0 vector_restores=0 scheduler_cycles=824000 result=ok",
            ]
        )

        with self.assertRaisesRegex(ValidationError, "vector_switches"):
            validate_log_text(fake_log)

    def test_validate_log_text_rejects_result_fail(self) -> None:
        fake_log = "\n".join(
            [
                "firstos-rvv ready profile=qemu-k1-aligned-int harts=8 rvv=on mode=benchmark",
                "policy=baseline total_switches=17 vector_switches=0 scheduler_cycles=824000 foreground_guard=ok",
                "kernel=stats-probe variant=baseline cycles=100 context_switches=7 vector_saves=0 vector_restores=0 scheduler_cycles=824000 result=fail",
            ]
        )

        with self.assertRaisesRegex(ValidationError, "result=fail"):
            validate_log_text(fake_log)


if __name__ == "__main__":
    unittest.main()
