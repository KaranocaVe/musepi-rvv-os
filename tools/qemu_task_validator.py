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
SCHED_COMPARE_PHASE_PREFIX = "sched-compare-phase "
SCHED_COMPARE_SUMMARY_PREFIX = "sched-compare-summary "
SHELL_PROMPT = "musepi$ "


class ValidationError(RuntimeError):
    pass


@dataclass(frozen=True)
class ValidationSummary:
    ready: Mapping[str, str]
    policy: Mapping[str, str]
    stats: Mapping[str, str]
    sched_compare_baseline: Mapping[str, str] | None = None
    sched_compare_vector_aware: Mapping[str, str] | None = None
    sched_compare_summary: Mapping[str, str] | None = None
    shell_checks: Mapping[str, str] | None = None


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
    matched = [
        line.strip() for line in text.splitlines() if line.strip().startswith(prefix)
    ]
    if not matched:
        raise ValidationError(f"missing required line with prefix {prefix!r}")
    return matched[-1]


def find_all_prefixed_lines(text: str, prefix: str) -> list[str]:
    matched = [
        line.strip() for line in text.splitlines() if line.strip().startswith(prefix)
    ]
    if not matched:
        raise ValidationError(f"missing required line with prefix {prefix!r}")
    return matched


def require_fields(
    fields: Mapping[str, str], required: tuple[str, ...], label: str
) -> None:
    missing = [key for key in required if key not in fields]
    if missing:
        raise ValidationError(
            f"missing required {label} field(s): {', '.join(missing)}"
        )


def require_non_negative_int_fields(
    fields: Mapping[str, str], keys: tuple[str, ...], label: str
) -> None:
    for key in keys:
        try:
            value = int(fields[key])
        except ValueError as exc:
            raise ValidationError(
                f"non-integer {label} field {key}={fields[key]!r}"
            ) from exc
        if value < 0:
            raise ValidationError(f"negative {label} field {key}={value}")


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
        (
            "policy",
            "total_switches",
            "vector_switches",
            "scheduler_cycles",
            "foreground_guard",
        ),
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

    require_non_negative_int_fields(
        policy, ("total_switches", "vector_switches", "scheduler_cycles"), "policy"
    )
    require_non_negative_int_fields(
        stats,
        (
            "cycles",
            "context_switches",
            "vector_saves",
            "vector_restores",
            "scheduler_cycles",
        ),
        "stats",
    )

    return ValidationSummary(ready=ready, policy=policy, stats=stats)


def parse_sched_compare_phases(text: str) -> tuple[dict[str, str], dict[str, str]]:
    phase_lines = find_all_prefixed_lines(text, SCHED_COMPARE_PHASE_PREFIX)
    phases: dict[str, dict[str, str]] = {}

    for line in phase_lines:
        fields = parse_kv_fields(line, SCHED_COMPARE_PHASE_PREFIX)
        require_fields(
            fields,
            (
                "policy",
                "cycles",
                "vector_switches",
                "vector_mixed_switches",
                "vector_affinity_hits",
                "context_switches",
                "scheduler_cycles",
                "failures",
                "result",
            ),
            "sched-compare-phase",
        )
        require_non_negative_int_fields(
            fields,
            (
                "cycles",
                "vector_switches",
                "vector_mixed_switches",
                "vector_affinity_hits",
                "context_switches",
                "scheduler_cycles",
                "failures",
            ),
            "sched-compare-phase",
        )
        phases[fields["policy"]] = fields

    if "baseline" not in phases or "vector-aware" not in phases:
        raise ValidationError(
            "sched-compare phases must include baseline and vector-aware"
        )

    return phases["baseline"], phases["vector-aware"]


def validate_sched_compare_summary(
    summary_fields: Mapping[str, str],
    baseline: Mapping[str, str],
    vector_aware: Mapping[str, str],
) -> None:
    require_fields(
        summary_fields,
        (
            "baseline_mixed",
            "vector_aware_mixed",
            "baseline_switches",
            "vector_aware_switches",
            "baseline_affinity_hits",
            "vector_aware_affinity_hits",
            "baseline_sched_cycles",
            "vector_aware_sched_cycles",
            "result",
        ),
        "sched-compare-summary",
    )
    require_non_negative_int_fields(
        summary_fields,
        (
            "baseline_mixed",
            "vector_aware_mixed",
            "baseline_switches",
            "vector_aware_switches",
            "baseline_affinity_hits",
            "vector_aware_affinity_hits",
            "baseline_sched_cycles",
            "vector_aware_sched_cycles",
        ),
        "sched-compare-summary",
    )
    if summary_fields["result"] != "ok":
        raise ValidationError(
            f"sched-compare summary result={summary_fields['result']!r}"
        )

    checks = (
        ("baseline_mixed", baseline["vector_mixed_switches"]),
        ("vector_aware_mixed", vector_aware["vector_mixed_switches"]),
        ("baseline_switches", baseline["vector_switches"]),
        ("vector_aware_switches", vector_aware["vector_switches"]),
        ("baseline_affinity_hits", baseline["vector_affinity_hits"]),
        ("vector_aware_affinity_hits", vector_aware["vector_affinity_hits"]),
        ("baseline_sched_cycles", baseline["scheduler_cycles"]),
        ("vector_aware_sched_cycles", vector_aware["scheduler_cycles"]),
    )
    for summary_key, expected in checks:
        if summary_fields[summary_key] != expected:
            raise ValidationError(
                f"sched-compare summary mismatch for {summary_key}: "
                f"{summary_fields[summary_key]!r} != {expected!r}"
            )

    for label, fields in (("baseline", baseline), ("vector-aware", vector_aware)):
        if fields["result"] != "ok":
            raise ValidationError(
                f"sched-compare phase {label} result={fields['result']!r}"
            )
        if fields["failures"] != "0":
            raise ValidationError(
                f"sched-compare phase {label} failures={fields['failures']!r}"
            )


def validate_sched_compare_log_text(text: str) -> ValidationSummary:
    ready_line = find_last_prefixed_line(text, READY_PREFIX)
    summary_line = find_last_prefixed_line(text, SCHED_COMPARE_SUMMARY_PREFIX)
    baseline_phase, vector_aware_phase = parse_sched_compare_phases(text)

    ready = parse_kv_fields(ready_line, READY_PREFIX)
    summary_fields = parse_kv_fields(summary_line, SCHED_COMPARE_SUMMARY_PREFIX)

    require_fields(ready, ("profile", "harts", "rvv", "mode"), "ready")
    if ready["harts"] != DEFAULT_PROFILE["QEMU_SMP"]:
        raise ValidationError(f"unexpected harts value: {ready['harts']}")
    if ready["rvv"] != "on":
        raise ValidationError(f"unexpected rvv value: {ready['rvv']}")
    if ready["mode"] != "sched-compare":
        raise ValidationError(f"unexpected mode value: {ready['mode']}")

    validate_sched_compare_summary(summary_fields, baseline_phase, vector_aware_phase)

    return ValidationSummary(
        ready=ready,
        policy={},
        stats={},
        sched_compare_baseline=baseline_phase,
        sched_compare_vector_aware=vector_aware_phase,
        sched_compare_summary=summary_fields,
    )


def validate_shell_log_text(text: str) -> ValidationSummary:
    ready_line = find_last_prefixed_line(text, READY_PREFIX)
    ready = parse_kv_fields(ready_line, READY_PREFIX)

    require_fields(ready, ("profile", "harts", "rvv", "mode"), "ready")
    if ready["harts"] != DEFAULT_PROFILE["QEMU_SMP"]:
        raise ValidationError(f"unexpected harts value: {ready['harts']}")
    if ready["rvv"] != "on":
        raise ValidationError(f"unexpected rvv value: {ready['rvv']}")
    if ready["mode"] != "shell":
        raise ValidationError(f"unexpected mode value: {ready['mode']}")

    required_snippets = (
        "MusePi shell ready",
        SHELL_PROMPT,
        "wait pid=",
        "echo",
        "bench",
        "hello",
        "/tmp",
        "abc",
        "bench-result ",
        "wait pid=2 status=0",
    )
    for snippet in required_snippets:
        if snippet not in text:
            raise ValidationError(
                f"missing required shell transcript snippet: {snippet!r}"
            )

    normalized = text.replace("\r\n", "\n").replace("\r", "\n")

    if "pwd\n/\n" not in normalized:
        raise ValidationError("missing root pwd transcript")
    if "cd .." not in normalized or normalized.count("pwd\n/\n") < 2:
        raise ValidationError("missing parent-directory traversal transcript")
    if (
        "write a hello" not in normalized
        or "cat a" not in normalized
        or "hello" not in normalized
    ):
        raise ValidationError("missing memfs write/read transcript")
    if (
        "ls /bin" not in normalized
        or "echo" not in normalized
        or "bench" not in normalized
    ):
        raise ValidationError("missing executable program-file transcript")
    if "run writefile /demo abc" not in normalized or "run cat /demo" not in normalized:
        raise ValidationError("missing spawned fd-api memfs transcript")
    if "run /bin/bench" not in normalized:
        raise ValidationError("missing path-based program spawn transcript")
    if "policy=vector-aware" not in normalized:
        raise ValidationError("missing policy switch transcript")
    if "kernel=stats-probe " not in normalized:
        raise ValidationError("missing benchmark/stats contract transcript")
    if "bench-result " not in normalized:
        raise ValidationError("missing bench workload completion transcript")
    if "result=ok" not in normalized:
        raise ValidationError("missing success contract line")

    return ValidationSummary(
        ready=ready,
        policy={},
        stats={},
        shell_checks={"result": "ok"},
    )


def run_command(
    command: list[str], cwd: Path, timeout: int | None = None
) -> subprocess.CompletedProcess[str]:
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
        raise ValidationError(
            f"command timed out after {timeout}s: {' '.join(command)}\n{output}"
        ) from exc


def build_kernel(mode: str) -> str:
    profile = dict(DEFAULT_PROFILE)

    if mode == "benchmark":
        profile["TASK_USER_MODE"] = "benchmark"
    if mode == "sched-compare":
        profile["TASK_USER_MODE"] = "sched-compare"
    if mode == "shell":
        profile["TASK_USER_MODE"] = "shell"

    command = ["make", "-C", "task"] + [
        f"{key}={value}" for key, value in profile.items()
    ]
    result = run_command(command, cwd=ROOT)
    if result.returncode != 0:
        raise ValidationError(
            f"build failed with exit code {result.returncode}\n{result.stdout}"
        )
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


def run_qemu(timeout_seconds: int, mode: str) -> str:
    command = qemu_command()
    process = subprocess.Popen(
        command,
        cwd=TASK_DIR,
        stdin=subprocess.PIPE if mode == "shell" else None,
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
    saw_sched_compare_summary = False
    read_buffer = ""
    shell_commands = [
        "pwd\n",
        "ps\n",
        "ls /bin\n",
        "mkdir /tmp\n",
        "cd /tmp\n",
        "pwd\n",
        "touch a\n",
        "write a hello\n",
        "cat a\n",
        "ls\n",
        "write b world\n",
        "cat /tmp/b\n",
        "cd ..\n",
        "pwd\n",
        "run echo hello\n",
        "wait\n",
        "run /bin/bench\n",
        "wait\n",
        "run writefile /demo abc\n",
        "wait\n",
        "run cat /demo\n",
        "wait\n",
        "run spin 20\n",
        "kill 5\n",
        "wait 5\n",
        "policy vector-aware\n",
        "stats reset\n",
        "bench\n",
        "wait\n",
    ]
    shell_command_index = 0
    shell_prompt_count = 0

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
                transcript = "".join(lines) + read_buffer
                if mode == "shell" and saw_ready and process.stdin is not None:
                    prompt_count = transcript.count(SHELL_PROMPT)
                    while (
                        shell_command_index < len(shell_commands)
                        and prompt_count > shell_prompt_count
                    ):
                        process.stdin.write(shell_commands[shell_command_index])
                        process.stdin.flush()
                        shell_command_index += 1
                        shell_prompt_count += 1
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
                    saw_sched_compare_summary = (
                        saw_sched_compare_summary
                        or stripped.startswith(SCHED_COMPARE_SUMMARY_PREFIX)
                    )
                    if mode == "sched-compare":
                        if saw_ready and saw_sched_compare_summary:
                            validate_sched_compare_log_text("".join(lines))
                            process.terminate()
                            try:
                                process.wait(timeout=2)
                            except subprocess.TimeoutExpired:
                                process.kill()
                                process.wait(timeout=2)
                            return "".join(lines)
                    elif mode == "shell":
                        current_text = "".join(lines) + read_buffer
                        if (
                            shell_command_index >= len(shell_commands)
                            and "wait pid=2 status=0" in current_text
                            and "bench-result " in current_text
                        ):
                            validate_shell_log_text(current_text)
                            process.terminate()
                            try:
                                process.wait(timeout=2)
                            except subprocess.TimeoutExpired:
                                process.kill()
                                process.wait(timeout=2)
                            return current_text
                    else:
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
        raise ValidationError(
            f"qemu exited with unexpected code {process.returncode}\n{output}"
        )
    raise ValidationError("qemu exited before emitting complete validation fields")


def save_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def emit_summary(summary: ValidationSummary) -> str:
    if summary.ready["mode"] == "sched-compare":
        assert summary.sched_compare_baseline is not None
        assert summary.sched_compare_vector_aware is not None
        assert summary.sched_compare_summary is not None
        return "\n".join(
            [
                "result=ok",
                f"ready_profile={summary.ready['profile']}",
                f"ready_harts={summary.ready['harts']}",
                f"ready_rvv={summary.ready['rvv']}",
                f"ready_mode={summary.ready['mode']}",
                f"baseline_switches={summary.sched_compare_baseline['vector_switches']}",
                f"vector_aware_switches={summary.sched_compare_vector_aware['vector_switches']}",
                f"baseline_affinity_hits={summary.sched_compare_baseline['vector_affinity_hits']}",
                f"vector_aware_affinity_hits={summary.sched_compare_vector_aware['vector_affinity_hits']}",
                f"baseline_sched_cycles={summary.sched_compare_baseline['scheduler_cycles']}",
                f"vector_aware_sched_cycles={summary.sched_compare_vector_aware['scheduler_cycles']}",
                f"summary_result={summary.sched_compare_summary['result']}",
            ]
        )
    if summary.ready["mode"] == "shell":
        return "\n".join(
            [
                "result=ok",
                f"ready_profile={summary.ready['profile']}",
                f"ready_harts={summary.ready['harts']}",
                f"ready_rvv={summary.ready['rvv']}",
                f"ready_mode={summary.ready['mode']}",
                "shell_result=ok",
            ]
        )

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
    parser = argparse.ArgumentParser(
        description="Build, run, and validate the task QEMU smoke output."
    )
    parser.add_argument(
        "--timeout", type=int, default=8, help="QEMU timeout in seconds"
    )
    parser.add_argument(
        "--log-path",
        type=Path,
        default=DEFAULT_LOG_PATH,
        help="Path for captured serial log",
    )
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
    parser.add_argument(
        "--mode",
        choices=("auto", "benchmark", "sched-compare", "shell"),
        default="auto",
        help="Validation contract to apply",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv or sys.argv[1:])
    captured_log = ""

    try:
        if args.validate_log is not None:
            captured_log = args.validate_log.read_text(encoding="utf-8")
        else:
            run_mode = "benchmark" if args.mode == "auto" else args.mode
            build_output = build_kernel(run_mode)
            save_text(args.summary_path.with_suffix(".build.log"), build_output)
            captured_log = run_qemu(args.timeout, run_mode)
        save_text(args.log_path, captured_log)

        if args.mode == "benchmark":
            summary = validate_log_text(captured_log)
        elif args.mode == "sched-compare":
            summary = validate_sched_compare_log_text(captured_log)
        elif args.mode == "shell":
            summary = validate_shell_log_text(captured_log)
        else:
            ready_line = find_last_prefixed_line(captured_log, READY_PREFIX)
            ready = parse_kv_fields(ready_line, READY_PREFIX)
            if ready.get("mode") == "sched-compare":
                summary = validate_sched_compare_log_text(captured_log)
            elif ready.get("mode") == "shell":
                summary = validate_shell_log_text(captured_log)
            else:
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
