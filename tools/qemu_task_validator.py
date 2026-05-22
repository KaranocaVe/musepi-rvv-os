from __future__ import annotations

import argparse
import os
import selectors
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Mapping


ROOT = Path(__file__).resolve().parents[2]
TASK_DIR = ROOT / "task"
EVIDENCE_DIR = ROOT / ".omo" / "evidence"
DEFAULT_LOG_PATH = EVIDENCE_DIR / "task-4-qemu-validation.log"
DEFAULT_PARSE_PATH = EVIDENCE_DIR / "task-4-host-validation.txt"
DEFAULT_PROFILE = {
    "PLATFORM": "qemu-virt-rv64",
    "TOOLCHAIN": "llvm",
    "RVV": "y",
    "QEMU_SMP": "8",
}
READY_PREFIX = "firstos-rvv ready "
POLICY_PREFIX = "policy="
STATS_PREFIX = "kernel=stats-probe "


class ValidationError(RuntimeError):
    pass


@dataclass(frozen=True)
class ValidationSummary:
    ready: Mapping[str, str]
    policy: Mapping[str, str]
    stats: Mapping[str, str]


def summary_has_runtime_progress(summary: ValidationSummary) -> bool:
    numeric_values = (
        int(summary.policy["total_switches"]),
        int(summary.policy["scheduler_cycles"]),
        int(summary.stats["cycles"]),
        int(summary.stats["context_switches"]),
        int(summary.stats["scheduler_cycles"]),
    )
    return any(value > 0 for value in numeric_values)


def parse_kv_fields(line: str, prefix: str) -> dict[str, str]:
    if not line.startswith(prefix):
        raise ValidationError(f"line does not start with expected prefix: {prefix!r}")

    fields: dict[str, str] = {}
    for token in line[len(prefix) :].split():
        if "=" not in token:
            continue
        key, value = token.split("=", 1)
        fields[key] = value
    return fields


def find_last_prefixed_line(text: str, prefix: str) -> str:
    matched = [line.strip() for line in text.splitlines() if line.strip().startswith(prefix)]
    if not matched:
        raise ValidationError(f"missing required line with prefix {prefix!r}")
    return matched[-1]


def require_fields(fields: Mapping[str, str], required: tuple[str, ...], label: str) -> None:
    missing = [key for key in required if key not in fields]
    if missing:
        raise ValidationError(f"missing required {label} field(s): {', '.join(missing)}")


def validate_log_text(text: str) -> ValidationSummary:
    ready_line = find_last_prefixed_line(text, READY_PREFIX)
    policy_line = find_last_prefixed_line(text, POLICY_PREFIX)
    stats_line = find_last_prefixed_line(text, STATS_PREFIX)

    ready = parse_kv_fields(ready_line, READY_PREFIX)
    policy = parse_kv_fields(policy_line, "")
    stats = parse_kv_fields(stats_line, STATS_PREFIX)

    require_fields(ready, ("profile", "harts", "rvv", "mode"), "ready")
    require_fields(
        policy,
        ("policy", "total_switches", "vector_switches", "scheduler_cycles", "foreground_guard"),
        "policy",
    )
    require_fields(
        stats,
        (
            "variant",
            "cycles",
            "context_switches",
            "vector_saves",
            "vector_restores",
            "scheduler_cycles",
            "result",
        ),
        "stats",
    )

    if ready["harts"] != DEFAULT_PROFILE["QEMU_SMP"]:
        raise ValidationError(f"unexpected harts value: {ready['harts']}")
    if ready["rvv"] != "on":
        raise ValidationError(f"unexpected rvv value: {ready['rvv']}")
    if ready["mode"] != "benchmark":
        raise ValidationError(f"unexpected mode value: {ready['mode']}")
    if policy["foreground_guard"] != "ok":
        raise ValidationError(f"foreground guard failed: {policy['foreground_guard']}")
    if stats["result"] == "fail":
        raise ValidationError("stats result=fail")
    if stats["result"] != "ok":
        raise ValidationError(f"unexpected stats result: {stats['result']}")
    if policy["policy"] != stats["variant"]:
        raise ValidationError(
            f"policy/stats mismatch: policy={policy['policy']} variant={stats['variant']}"
        )

    for label, fields, keys in (
        ("policy", policy, ("total_switches", "vector_switches", "scheduler_cycles")),
        (
            "stats",
            stats,
            ("cycles", "context_switches", "vector_saves", "vector_restores", "scheduler_cycles"),
        ),
    ):
        for key in keys:
            try:
                value = int(fields[key])
            except ValueError as exc:
                raise ValidationError(f"non-integer {label} field {key}={fields[key]!r}") from exc
            if value < 0:
                raise ValidationError(f"negative {label} field {key}={value}")

    return ValidationSummary(ready=ready, policy=policy, stats=stats)


def run_command(command: list[str], cwd: Path, timeout: int | None = None) -> subprocess.CompletedProcess[str]:
    try:
        return subprocess.run(
            command,
            cwd=cwd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as exc:
        output = exc.stdout or ""
        raise ValidationError(f"command timed out after {timeout}s: {' '.join(command)}\n{output}") from exc


def build_kernel() -> str:
    command = ["make", "-C", "task"] + [f"{key}={value}" for key, value in DEFAULT_PROFILE.items()]
    result = run_command(command, cwd=ROOT)
    if result.returncode != 0:
        raise ValidationError(f"build failed with exit code {result.returncode}\n{result.stdout}")
    return result.stdout


def qemu_command() -> list[str]:
    return [
        "qemu-system-riscv64",
        "-nographic",
        "-smp",
        DEFAULT_PROFILE["QEMU_SMP"],
        "-machine",
        "virt",
        "-cpu",
        "max,v=true,vlen=128,elen=64",
        "-kernel",
        str(TASK_DIR / "out" / DEFAULT_PROFILE["PLATFORM"] / "os.elf"),
    ]


def run_qemu(timeout_seconds: int) -> str:
    command = qemu_command()
    process = subprocess.Popen(
        command,
        cwd=TASK_DIR,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    lines: list[str] = []
    deadline = time.monotonic() + timeout_seconds
    saw_ready = False
    saw_policy = False
    saw_stats = False
    read_buffer = ""

    try:
        if process.stdout is None:
            raise ValidationError("qemu stdout pipe is unavailable")

        selector = selectors.DefaultSelector()
        stdout_fd = process.stdout.fileno()
        os.set_blocking(stdout_fd, False)
        selector.register(stdout_fd, selectors.EVENT_READ)

        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise ValidationError(f"qemu timed out after {timeout_seconds}s")

            events = selector.select(timeout=min(0.2, remaining))
            for key, _ in events:
                chunk = os.read(key.fd, 4096).decode("utf-8", errors="replace")
                if not chunk:
                    continue
                read_buffer += chunk
                while True:
                    newline_index = read_buffer.find("\n")
                    if newline_index < 0:
                        break
                    line = read_buffer[: newline_index + 1]
                    read_buffer = read_buffer[newline_index + 1 :]
                    lines.append(line)
                    stripped = line.strip()
                    saw_ready = saw_ready or stripped.startswith(READY_PREFIX)
                    saw_policy = saw_policy or stripped.startswith(POLICY_PREFIX)
                    saw_stats = saw_stats or stripped.startswith(STATS_PREFIX)
                    if saw_ready and saw_policy and saw_stats:
                        summary = validate_log_text("".join(lines))
                        if summary_has_runtime_progress(summary):
                            process.terminate()
                            try:
                                process.wait(timeout=2)
                            except subprocess.TimeoutExpired:
                                process.kill()
                                process.wait(timeout=2)
                            return "".join(lines)

            if process.poll() is not None:
                break
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=2)

    if read_buffer:
        lines.append(read_buffer)
    output = "".join(lines)
    if process.returncode not in (0, -15, 143):
        raise ValidationError(f"qemu exited with unexpected code {process.returncode}\n{output}")
    raise ValidationError("qemu exited before emitting complete validation fields")


def save_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def emit_summary(summary: ValidationSummary) -> str:
    return "\n".join(
        [
            "result=ok",
            f"ready_profile={summary.ready['profile']}",
            f"ready_harts={summary.ready['harts']}",
            f"ready_rvv={summary.ready['rvv']}",
            f"ready_mode={summary.ready['mode']}",
            f"policy={summary.policy['policy']}",
            f"total_switches={summary.policy['total_switches']}",
            f"vector_switches={summary.policy['vector_switches']}",
            f"scheduler_cycles={summary.policy['scheduler_cycles']}",
            f"foreground_guard={summary.policy['foreground_guard']}",
            f"stats_variant={summary.stats['variant']}",
            f"stats_cycles={summary.stats['cycles']}",
            f"stats_context_switches={summary.stats['context_switches']}",
            f"stats_result={summary.stats['result']}",
        ]
    )


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Build, run, and validate the task QEMU smoke output.")
    parser.add_argument("--timeout", type=int, default=8, help="QEMU timeout in seconds")
    parser.add_argument("--log-path", type=Path, default=DEFAULT_LOG_PATH, help="Path for captured serial log")
    parser.add_argument(
        "--summary-path",
        type=Path,
        default=DEFAULT_PARSE_PATH,
        help="Path for parsed validation summary",
    )
    parser.add_argument(
        "--validate-log",
        type=Path,
        default=None,
        help="Validate an existing log file instead of building and running QEMU",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv or sys.argv[1:])
    captured_log = ""

    try:
        if args.validate_log is not None:
            captured_log = args.validate_log.read_text(encoding="utf-8")
        else:
            build_output = build_kernel()
            save_text(args.summary_path.with_suffix(".build.log"), build_output)
            captured_log = run_qemu(args.timeout)
        save_text(args.log_path, captured_log)

        summary = validate_log_text(captured_log)
        summary_text = emit_summary(summary)
        save_text(args.summary_path, summary_text + "\n")
        print(summary_text)
        return 0
    except (OSError, ValidationError) as exc:
        if captured_log:
            save_text(args.log_path, captured_log)
        failure_text = f"result=fail\nreason={exc}\n"
        save_text(args.summary_path, failure_text)
        print(failure_text, file=sys.stderr, end="")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
