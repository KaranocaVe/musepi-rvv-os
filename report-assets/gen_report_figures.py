#!/usr/bin/env python3

from __future__ import annotations

import json
import re
from pathlib import Path

import matplotlib.pyplot as plt
from matplotlib import font_manager
from matplotlib.font_manager import FontProperties


ROOT = Path("/Users/karanocave/Code/MusePiPro")
BENCH_LOG_PATH = ROOT / "serial-2026-05-28-225518.log"
SYSTEM_LOG_PATH = ROOT / "serial-2026-05-28-170214.log"
OUT_DIR = ROOT / "report-assets"


BENCH_RE = re.compile(
    r"benchmark-table kernel=(?P<kernel>\w+) aggregation=(?P<agg>\w+) "
    r"scalar=(?P<scalar>-?\d+) rvv=(?P<rvv>-?\d+) "
    r"parallel_rvv=(?P<parallel>-?\d+) speedup_rvv_milli=(?P<speedup_rvv>-?\d+) "
    r"speedup_parallel_milli=(?P<speedup_parallel>-?\d+)"
)

SCHED_RE = re.compile(
    r"sched-compare-summary baseline_mixed=(?P<baseline_mixed>-?\d+) "
    r"vector_aware_mixed=(?P<vector_aware_mixed>-?\d+) "
    r"baseline_switches=(?P<baseline_switches>-?\d+) "
    r"vector_aware_switches=(?P<vector_aware_switches>-?\d+) "
    r"baseline_affinity_hits=(?P<baseline_affinity_hits>-?\d+) "
    r"vector_aware_affinity_hits=(?P<vector_aware_affinity_hits>-?\d+) "
    r"baseline_sched_cycles=(?P<baseline_sched_cycles>-?\d+) "
    r"vector_aware_sched_cycles=(?P<vector_aware_sched_cycles>-?\d+)"
)

PROF_RE = re.compile(
    r"prof-hart hart=(?P<hart>\d+) samples=(?P<samples>\d+) cycles=(?P<cycles>-?\d+) "
    r"instret=(?P<instret>-?\d+) branch_misses=(?P<branch_misses>-?\d+) "
    r"backend_stalls=(?P<backend_stalls>-?\d+) icache_misses=(?P<icache_misses>-?\d+) "
    r"dcache_misses=(?P<dcache_misses>-?\d+) result=ok"
)

FONT_PROP: FontProperties | None = None


def configure_fonts() -> None:
    global FONT_PROP

    candidates = [
        "Source Han Sans CN",
        "Hiragino Sans GB",
        "Songti SC",
        "STHeiti",
        "Heiti TC",
        "PingFang HK",
    ]
    font_path = None
    for candidate in candidates:
        try:
            font_path = font_manager.findfont(candidate, fallback_to_default=False)
            break
        except Exception:
            continue
    if font_path is not None:
        FONT_PROP = FontProperties(fname=font_path)
        plt.rcParams["font.sans-serif"] = [FONT_PROP.get_name()]
        plt.rcParams["font.family"] = "sans-serif"
    plt.rcParams["axes.unicode_minus"] = False


def apply_font(*artists) -> None:
    if FONT_PROP is None:
        return
    for artist in artists:
        if artist is None:
            continue
        if isinstance(artist, (list, tuple)):
            apply_font(*artist)
            continue
        if hasattr(artist, "set_fontproperties"):
            artist.set_fontproperties(FONT_PROP)


def load_log_lines(path: Path) -> list[str]:
    raw = path.read_bytes().replace(b"\x00", b"")
    return raw.decode("utf-8", "ignore").splitlines()


def parse_bench(lines: list[str]) -> list[dict[str, int | str]]:
    rows: list[dict[str, int | str]] = []
    for line in lines:
        match = BENCH_RE.search(line)
        if match is None:
            continue
        row: dict[str, int | str] = {
            "kernel": match.group("kernel"),
            "aggregation": match.group("agg"),
        }
        for key in (
            "scalar",
            "rvv",
            "parallel",
            "speedup_rvv",
            "speedup_parallel",
        ):
            row[key] = int(match.group(key))
        rows.append(row)
    if not rows:
        raise RuntimeError("no benchmark rows found")
    return rows


def parse_sched(lines: list[str]) -> dict[str, int]:
    for line in lines:
        match = SCHED_RE.search(line)
        if match is None:
            continue
        return {key: int(value) for key, value in match.groupdict().items()}
    raise RuntimeError("no sched summary found")


def parse_prof(lines: list[str]) -> list[dict[str, int]]:
    prof_reset_idx = -1
    for i, line in enumerate(lines):
        if "prof reset" in line:
            prof_reset_idx = i
    if prof_reset_idx < 0:
        raise RuntimeError("no prof reset marker found")

    rows: list[dict[str, int]] = []
    seen_harts: set[int] = set()
    for line in lines[prof_reset_idx + 1 :]:
        if "[/] musepi$ prof trace" in line:
            break
        match = PROF_RE.search(line)
        if match is None:
            continue
        row = {key: int(value) for key, value in match.groupdict().items()}
        if row["hart"] in seen_harts:
            continue
        seen_harts.add(row["hart"])
        rows.append(row)
    rows.sort(key=lambda item: item["hart"])
    if not rows:
        raise RuntimeError("no prof rows found")
    return rows


def make_bench_figure(rows: list[dict[str, int | str]]) -> None:
    kernels = [str(row["kernel"]) for row in rows]
    scalar = [int(row["scalar"]) for row in rows]
    rvv = [int(row["rvv"]) for row in rows]
    parallel = [max(1, int(row["parallel"])) for row in rows]
    rvv_speedup = [s / r for s, r in zip(scalar, rvv)]
    parallel_speedup = [s / p for s, p in zip(scalar, parallel)]

    x = list(range(len(kernels)))
    width = 0.24

    plt.style.use("seaborn-v0_8-whitegrid")
    fig, (ax_cycles, ax_speedup) = plt.subplots(
        2,
        1,
        figsize=(12, 8.2),
        gridspec_kw={"height_ratios": [2.2, 1.2]},
    )

    ax_cycles.bar(
        [v - width for v in x],
        scalar,
        width,
        label="scalar",
        color="#6987B8",
    )
    ax_cycles.bar(
        x,
        rvv,
        width,
        label="rvv",
        color="#D99A1B",
    )
    ax_cycles.bar(
        [v + width for v in x],
        parallel,
        width,
        label="parallel-rvv",
        color="#B84A3C",
    )
    ax_cycles.set_yscale("log")
    ax_cycles.set_xticks(x)
    ax_cycles.set_xticklabels(kernels)
    ax_cycles.set_ylabel("中位 cycles（对数坐标）")
    ax_cycles.set_title("K1 基准周期对比")
    legend1 = ax_cycles.legend(loc="upper left")

    ax_speedup.plot(
        x,
        rvv_speedup,
        marker="o",
        markersize=7,
        linewidth=1.5,
        label="RVV 相对 scalar 加速比",
        color="#3C6E71",
    )
    ax_speedup.plot(
        x,
        parallel_speedup,
        marker="s",
        markersize=7,
        linewidth=1.5,
        label="parallel-rvv 相对 scalar 加速比",
        color="#B84A3C",
    )
    ax_speedup.axhline(1.0, color="#666666", linewidth=1.0, linestyle="--")
    ax_speedup.set_ylim(0.0, 12.5)
    ax_speedup.set_yticks([0, 1, 2, 4, 6, 8, 10, 12])
    ax_speedup.set_xticks(x)
    ax_speedup.set_xticklabels(kernels)
    ax_speedup.set_ylabel("相对 scalar 的速度比")
    ax_speedup.set_xlabel("内核")
    ax_speedup.set_title("相对 scalar 的速度比")
    legend2 = ax_speedup.legend(loc="upper right")
    apply_font(
        ax_cycles.title,
        ax_cycles.xaxis.label,
        ax_cycles.yaxis.label,
        ax_cycles.get_xticklabels(),
        ax_cycles.get_yticklabels(),
        ax_speedup.title,
        ax_speedup.xaxis.label,
        ax_speedup.yaxis.label,
        ax_speedup.get_xticklabels(),
        ax_speedup.get_yticklabels(),
        legend1.get_texts(),
        legend2.get_texts(),
    )

    fig.tight_layout(rect=[0, 0, 1, 0.98])
    fig.savefig(OUT_DIR / "bench-overview.png", dpi=180)
    plt.close(fig)

def make_sched_figure(summary: dict[str, int]) -> None:
    plt.style.use("seaborn-v0_8-whitegrid")
    fig, (ax_counts, ax_cycles) = plt.subplots(
        1,
        2,
        figsize=(12, 5.2),
        gridspec_kw={"width_ratios": [1.1, 1.0]},
    )

    labels = ["混合切换", "向量切换"]
    baseline_counts = [
        summary["baseline_mixed"],
        summary["baseline_switches"],
    ]
    vector_counts = [
        summary["vector_aware_mixed"],
        summary["vector_aware_switches"],
    ]
    x = [0, 1]
    width = 0.32

    ax_counts.bar(
        [v - width / 2 for v in x],
        baseline_counts,
        width,
        label="baseline",
        color="#708E3A",
    )
    ax_counts.bar(
        [v + width / 2 for v in x],
        vector_counts,
        width,
        label="vector-aware",
        color="#335C81",
    )
    ax_counts.set_xticks(x)
    ax_counts.set_xticklabels(labels)
    ax_counts.set_ylabel("次数")
    ax_counts.set_title("切换行为")
    legend = ax_counts.legend(loc="upper right")

    cycle_labels = ["baseline", "vector-aware"]
    cycle_values = [
        summary["baseline_sched_cycles"],
        summary["vector_aware_sched_cycles"],
    ]
    ax_cycles.bar(cycle_labels, cycle_values, color=["#708E3A", "#335C81"])
    ax_cycles.set_ylabel("scheduler cycles")
    ax_cycles.set_title("调度器开销")

    title = fig.suptitle("向量感知调度对比", fontsize=16)
    apply_font(
        title,
        ax_counts.title,
        ax_counts.xaxis.label,
        ax_counts.yaxis.label,
        ax_counts.get_xticklabels(),
        ax_counts.get_yticklabels(),
        ax_cycles.title,
        ax_cycles.xaxis.label,
        ax_cycles.yaxis.label,
        ax_cycles.get_xticklabels(),
        ax_cycles.get_yticklabels(),
        legend.get_texts(),
    )
    fig.tight_layout(rect=[0, 0, 1, 0.95])
    fig.savefig(OUT_DIR / "sched-compare.png", dpi=180)
    plt.close(fig)


def make_pmu_figure(rows: list[dict[str, int]]) -> None:
    harts = [f"hart{row['hart']}" for row in rows]
    branch = [row["branch_misses"] for row in rows]
    backend = [row["backend_stalls"] for row in rows]
    icache = [row["icache_misses"] for row in rows]
    dcache = [row["dcache_misses"] for row in rows]

    x = list(range(len(harts)))
    width = 0.28

    plt.style.use("seaborn-v0_8-whitegrid")
    fig, (ax_misses, ax_backend) = plt.subplots(
        2,
        1,
        figsize=(11.5, 7.8),
        gridspec_kw={"height_ratios": [1.35, 1.0]},
    )

    ax_misses.bar(
        [v - width for v in x],
        branch,
        width,
        label="branch_misses",
        color="#6987B8",
    )
    ax_misses.bar(
        x,
        icache,
        width,
        label="icache_misses",
        color="#86A24A",
    )
    ax_misses.bar(
        [v + width for v in x],
        dcache,
        width,
        label="dcache_misses",
        color="#D29A1B",
    )
    ax_misses.set_xticks(x)
    ax_misses.set_xticklabels(harts)
    ax_misses.set_ylabel("计数值")
    ax_misses.set_title("分支与缓存相关事件")
    legend = ax_misses.legend(loc="upper left", ncols=3)

    ax_backend.bar(harts, backend, color="#B84A3C")
    ax_backend.set_yscale("log")
    ax_backend.set_ylabel("backend_stalls（对数坐标）")
    ax_backend.set_title("后端停顿事件")

    title = fig.suptitle("per-hart PMU 计数", fontsize=16)
    apply_font(
        title,
        ax_misses.title,
        ax_misses.xaxis.label,
        ax_misses.yaxis.label,
        ax_misses.get_xticklabels(),
        ax_misses.get_yticklabels(),
        ax_backend.title,
        ax_backend.xaxis.label,
        ax_backend.yaxis.label,
        ax_backend.get_xticklabels(),
        ax_backend.get_yticklabels(),
        legend.get_texts(),
    )
    fig.tight_layout(rect=[0, 0, 1, 0.96])
    fig.savefig(OUT_DIR / "pmu-per-hart.png", dpi=180)
    plt.close(fig)


def main() -> None:
    configure_fonts()
    bench_lines = load_log_lines(BENCH_LOG_PATH)
    system_lines = load_log_lines(SYSTEM_LOG_PATH)
    bench_rows = parse_bench(bench_lines)
    sched_summary = parse_sched(system_lines)
    prof_rows = parse_prof(system_lines)

    make_bench_figure(bench_rows)
    make_sched_figure(sched_summary)
    make_pmu_figure(prof_rows)

    summary = {
        "sources": {
            "bench_log": str(BENCH_LOG_PATH),
            "system_log": str(SYSTEM_LOG_PATH),
        },
        "bench_rows": bench_rows,
        "sched_summary": sched_summary,
        "prof_rows": prof_rows,
    }
    (OUT_DIR / "report-data-summary.json").write_text(
        json.dumps(summary, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
