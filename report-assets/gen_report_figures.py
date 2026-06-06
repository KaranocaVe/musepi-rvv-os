#!/usr/bin/env python3

"""
生成 musepi-rvv-os/report-assets/ 下的图表（双语版）。

数据源：musepi-rvv-os/report-logs/ 下的两份实板串口日志
- serial-2026-05-28-225518.log   HPC benchmark 日志（bench 数据）
- serial-2026-05-28-170214.log   系统级日志（sched / prof 数据）

风格：基于 ~/.matplotlib/matplotlibrc（保留 serif、300 dpi、SVG 输出），
本脚本再以 context 形式叠加 seaborn-v0_8-whitegrid 与自定义调色板。

语言：
- --lang zh   输出到 report-assets/，报告正文用
- --lang en   输出到 report-assets/en/，README 英文版用

用法：
    python3 gen_report_figures.py            # 默认中文
    python3 gen_report_figures.py --lang en  # 英文版
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

import matplotlib.pyplot as plt
from matplotlib.ticker import FuncFormatter

ROOT = Path("/Users/karanocave/Downloads/musepi-rvv-os")
BENCH_LOG_PATH = ROOT / "report-logs" / "serial-2026-05-28-225518.log"
SYSTEM_LOG_PATH = ROOT / "report-logs" / "serial-2026-05-28-170214.log"
OUT_DIR = ROOT / "report-assets"

PALETTE = {
    "scalar":        "#4C72B0",
    "rvv":           "#DD8452",
    "parallel":      "#55A467",
    "baseline":      "#8172B2",
    "vector_aware":  "#C44E52",
}
LABEL_FMT_K = FuncFormatter(lambda x, _: f"{x/1e3:.0f}k" if x >= 1e3 else f"{x:.0f}")
LABEL_FMT_M = FuncFormatter(lambda x, _: f"{x/1e6:.1f}M")

STYLE = "seaborn-v0_8-whitegrid"

# ---------------------------------------------------------------------------
# 双语文案
# ---------------------------------------------------------------------------
TEXTS = {
    "zh": {
        "bench_suptitle": "K1 实板 benchmark 总览（vecadd / saxpy / stencil / dot / matvec）",
        "bench_cycles_title": "中位 cycles  ·  K1 实板 benchmark",
        "bench_cycles_ylabel": "中位 cycles（对数坐标）",
        "bench_speedup_title": "加速比  ·  >1 表示更快",
        "bench_speedup_ylabel": "相对 scalar 的速度比（x）",
        "bench_speedup_rvv_label": "RVV 相对 scalar 加速比",
        "bench_speedup_parallel_label": "parallel-rvv 相对 scalar 加速比",
        "parallel_title": "parallel-rvv 相对 scalar 的加速比  ·  >1 表示并行版更快",
        "parallel_xlabel": "加速比（x）",
        "parallel_parity": " scalar 持平",
        "parallel_annot": "workload 依赖明显：\n仅 matvec 在当前板级参数下\n从并行 RVV 中获益",
        "sched_suptitle": "向量感知调度对比  ·  baseline vs vector-aware",
        "sched_counts_title": "切换行为",
        "sched_counts_ylabel": "切换次数（对数坐标）",
        "sched_switches_labels": ("混合切换", "向量切换"),
        "sched_cycles_title": "调度器开销",
        "sched_cycles_ylabel": "scheduler cycles",
        "sched_cycles_drop_text": "vector-aware 下降 {pct:.1f}%",
        "pmu_suptitle": "per-hart PMU 计数  ·  prof reset 后的第一组采样",
        "pmu_titles": ("分支预测失效", "icache 失效", "dcache 失效", "后端停顿"),
        "pmu_ylabel": "计数值（对数）",
    },
    "en": {
        "bench_suptitle": "K1 board benchmark overview (vecadd / saxpy / stencil / dot / matvec)",
        "bench_cycles_title": "Median cycles · K1 board benchmark",
        "bench_cycles_ylabel": "Median cycles (log scale)",
        "bench_speedup_title": "Speedup · >1 means faster",
        "bench_speedup_ylabel": "Speedup vs scalar (×)",
        "bench_speedup_rvv_label": "RVV vs scalar",
        "bench_speedup_parallel_label": "parallel-rvv vs scalar",
        "parallel_title": "parallel-rvv speedup over scalar · >1 means parallel wins",
        "parallel_xlabel": "Speedup (×)",
        "parallel_parity": " scalar parity",
        "parallel_annot": "Workload-dependent:\nonly matvec benefits from\nparallel RVV at current settings",
        "sched_suptitle": "Vector-aware scheduling comparison · baseline vs vector-aware",
        "sched_counts_title": "Switch behavior",
        "sched_counts_ylabel": "Switch count (log scale)",
        "sched_switches_labels": ("mixed switches", "vector switches"),
        "sched_cycles_title": "Scheduler overhead",
        "sched_cycles_ylabel": "scheduler cycles",
        "sched_cycles_drop_text": "vector-aware reduces by {pct:.1f}%",
        "pmu_suptitle": "Per-hart PMU counters · first sample set after prof reset",
        "pmu_titles": ("Branch misses", "icache misses", "dcache misses", "Backend stalls"),
        "pmu_ylabel": "Count (log)",
    },
}


def T(key: str) -> str:
    """当前语言下的文案查表。"""
    return TEXTS[LANG][key]


# ---------------------------------------------------------------------------
# 日志解析
# ---------------------------------------------------------------------------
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


def load_log_lines(path: Path) -> list[str]:
    return path.read_bytes().replace(b"\x00", b"").decode("utf-8", "ignore").splitlines()


def parse_bench(lines: list[str]) -> list[dict]:
    rows: list[dict] = []
    for line in lines:
        m = BENCH_RE.search(line)
        if m is None:
            continue
        row: dict = {"kernel": m.group("kernel"), "aggregation": m.group("agg")}
        for key in ("scalar", "rvv", "parallel", "speedup_rvv", "speedup_parallel"):
            row[key] = int(m.group(key))
        rows.append(row)
    if not rows:
        raise RuntimeError("no benchmark rows found")
    return rows


def parse_sched(lines: list[str]) -> dict[str, int]:
    for line in lines:
        m = SCHED_RE.search(line)
        if m is None:
            continue
        return {k: int(v) for k, v in m.groupdict().items()}
    raise RuntimeError("no sched summary found")


def parse_prof(lines: list[str]) -> list[dict]:
    prof_reset_idx = next(
        (i for i, line in enumerate(lines) if "prof reset" in line), -1
    )
    if prof_reset_idx < 0:
        raise RuntimeError("no prof reset marker found")

    rows: list[dict] = []
    seen_harts: set[int] = set()
    for line in lines[prof_reset_idx + 1:]:
        if "[/] musepi$ prof trace" in line:
            break
        m = PROF_RE.search(line)
        if m is None:
            continue
        row = {k: int(v) for k, v in m.groupdict().items()}
        if row["hart"] in seen_harts:
            continue
        seen_harts.add(row["hart"])
        rows.append(row)
    rows.sort(key=lambda r: r["hart"])
    if not rows:
        raise RuntimeError("no prof rows found")
    return rows


# ---------------------------------------------------------------------------
# 工具
# ---------------------------------------------------------------------------
def _restore_rc_fonts() -> None:
    """seaborn style 会把字体改成 sans-serif/Arial。还原到 rc 里的 serif/思源宋体。"""
    plt.rcParams["font.family"] = "serif"
    plt.rcParams["font.sans-serif"] = [
        "Source Han Sans CN", "Noto Sans CJK SC", "Arial", "Helvetica",
    ]
    plt.rcParams["axes.unicode_minus"] = False


def _save(fig, name: str) -> None:
    fig.savefig(OUT_DIR / f"{name}.svg")
    fig.savefig(OUT_DIR / f"{name}.png")
    plt.close(fig)


def _label_bars(ax, bars, values, *, fmt="{:,.0f}", offset_ratio=0.01) -> None:
    span = ax.get_ylim()[1] - ax.get_ylim()[0]
    pad = span * offset_ratio
    for bar, v in zip(bars, values):
        if hasattr(bar, "get_x"):
            x = bar.get_x() + bar.get_width() / 2
            y = bar.get_height()
            ax.text(x, y + pad, fmt.format(v), ha="center", va="bottom", fontsize=9)
        else:
            y = bar.get_y() + bar.get_height() / 2
            x = bar.get_width()
            ax.text(x + pad, y, fmt.format(v), ha="left", va="center", fontsize=9)


# ---------------------------------------------------------------------------
# 图 1：K1 基准周期对比 + 加速比
# ---------------------------------------------------------------------------
def make_bench_figure(rows: list[dict]) -> None:
    kernels = [r["kernel"] for r in rows]
    scalar = [r["scalar"] for r in rows]
    rvv = [r["rvv"] for r in rows]
    parallel = [max(1, r["parallel"]) for r in rows]
    rvv_speedup = [s / r for s, r in zip(scalar, rvv)]
    parallel_speedup = [s / p for s, p in zip(scalar, parallel)]

    x = list(range(len(kernels)))
    width = 0.26

    with plt.style.context(STYLE):
        _restore_rc_fonts()
        fig, (ax_cycles, ax_speedup) = plt.subplots(
            1, 2, figsize=(14, 6),
            gridspec_kw={"width_ratios": [1.4, 1.0]},
        )

        b1 = ax_cycles.bar([v - width for v in x], scalar, width,
                           label="scalar", color=PALETTE["scalar"])
        b2 = ax_cycles.bar(x, rvv, width,
                           label="rvv", color=PALETTE["rvv"])
        b3 = ax_cycles.bar([v + width for v in x], parallel, width,
                           label="parallel-rvv", color=PALETTE["parallel"])
        ax_cycles.set_yscale("log")
        ax_cycles.yaxis.set_major_formatter(LABEL_FMT_K)
        ax_cycles.set_xticks(x)
        ax_cycles.set_xticklabels(kernels)
        ax_cycles.set_ylabel(T("bench_cycles_ylabel"))
        ax_cycles.set_title(T("bench_cycles_title"))
        ax_cycles.legend(loc="upper left", frameon=True, framealpha=0.95)
        _label_bars(ax_cycles, b1, scalar, fmt="{:,}")
        _label_bars(ax_cycles, b2, rvv, fmt="{:,}")
        _label_bars(ax_cycles, b3, parallel, fmt="{:,}")

        ax_speedup.plot(x, rvv_speedup, marker="o", markersize=9,
                        linewidth=2.2, label=T("bench_speedup_rvv_label"),
                        color=PALETTE["rvv"])
        ax_speedup.plot(x, parallel_speedup, marker="s", markersize=9,
                        linewidth=2.2, label=T("bench_speedup_parallel_label"),
                        color=PALETTE["parallel"])
        ax_speedup.axhline(1.0, color="#666666", linewidth=1.0, linestyle="--", alpha=0.7)
        ax_speedup.set_xticks(x)
        ax_speedup.set_xticklabels(kernels)
        ax_speedup.set_ylabel(T("bench_speedup_ylabel"))
        ax_speedup.set_title(T("bench_speedup_title"))
        ax_speedup.legend(loc="upper left", frameon=True, framealpha=0.95)
        for xi, v in zip(x, rvv_speedup):
            ax_speedup.text(xi, v + 0.25, f"{v:.2f}×", ha="center", va="bottom",
                            fontsize=9, color=PALETTE["rvv"])
        for xi, v in zip(x, parallel_speedup):
            ax_speedup.text(xi, v + 0.25, f"{v:.2f}×", ha="center", va="bottom",
                            fontsize=9, color=PALETTE["parallel"])

        fig.suptitle(T("bench_suptitle"), fontsize=14, fontweight="bold", y=1.00)
        fig.tight_layout(rect=[0, 0, 1, 0.96])
        _save(fig, "bench-overview")


# ---------------------------------------------------------------------------
# 图 2：parallel-rvv 相对 scalar 的加速比
# ---------------------------------------------------------------------------
def make_bench_parallel_figure(rows: list[dict]) -> None:
    kernels = [r["kernel"] for r in rows]
    speedup = [r["scalar"] / max(1, r["parallel"]) for r in rows]

    with plt.style.context(STYLE):
        _restore_rc_fonts()
        fig, ax = plt.subplots(figsize=(10, 5.5))
        order = sorted(range(len(kernels)), key=lambda i: speedup[i])
        y = list(range(len(kernels)))
        ks = [kernels[i] for i in order]
        vs = [speedup[i] for i in order]
        colors = [PALETTE["parallel"] if v >= 1.0 else "#C44E52" for v in vs]

        bars = ax.barh(y, vs, color=colors)
        ax.axvline(1.0, color="#666666", linewidth=1.0, linestyle="--", alpha=0.7)
        ax.text(1.0, len(kernels) - 0.4, T("parallel_parity"), color="#666666",
                fontsize=9, ha="left", va="bottom")
        ax.set_yticks(y)
        ax.set_yticklabels(ks)
        ax.set_xlabel(T("parallel_xlabel"))
        ax.set_title(T("parallel_title"), fontsize=13)
        ax.invert_yaxis()
        for bar, v in zip(bars, vs):
            ax.text(bar.get_width() + 0.05, bar.get_y() + bar.get_height() / 2,
                    f"{v:.2f}×", ha="left", va="center", fontsize=10)

        ax.annotate(
            T("parallel_annot"),
            xy=(max(vs), 0), xytext=(max(vs) * 0.55, 1.0),
            fontsize=9, color="#444444",
            arrowprops=dict(arrowstyle="->", color="#888888", lw=1.0),
        )

        fig.tight_layout()
        _save(fig, "bench-parallel-cycles")


# ---------------------------------------------------------------------------
# 图 3：向量感知调度对比
# ---------------------------------------------------------------------------
def make_sched_figure(summary: dict) -> None:
    label_mixed, label_vector = T("sched_switches_labels")
    with plt.style.context(STYLE):
        _restore_rc_fonts()
        fig, (ax_counts, ax_cycles) = plt.subplots(
            1, 2, figsize=(14, 5.5),
            gridspec_kw={"width_ratios": [1.2, 1.0]},
        )

        labels = [label_mixed, label_vector]
        baseline_counts = [summary["baseline_mixed"], summary["baseline_switches"]]
        vector_counts = [summary["vector_aware_mixed"], summary["vector_aware_switches"]]
        x = [0, 1]
        width = 0.32

        b1 = ax_counts.bar([v - width / 2 for v in x], baseline_counts, width,
                           label="baseline", color=PALETTE["baseline"])
        b2 = ax_counts.bar([v + width / 2 for v in x], vector_counts, width,
                           label="vector-aware", color=PALETTE["vector_aware"])
        ax_counts.set_yscale("log")
        ax_counts.set_xticks(x)
        ax_counts.set_xticklabels(labels)
        ax_counts.set_ylabel(T("sched_counts_ylabel"))
        ax_counts.set_title(T("sched_counts_title"))
        ax_counts.legend(loc="upper left", frameon=True, framealpha=0.95)
        _label_bars(ax_counts, b1, baseline_counts, fmt="{:,}")
        _label_bars(ax_counts, b2, vector_counts, fmt="{:,}")

        for xi, b, v in zip(x, baseline_counts, vector_counts):
            drop = (b - v) / b * 100
            ax_counts.text(xi, max(b, v) * 1.25, f"↓ {drop:.1f}%",
                           ha="center", va="bottom", fontsize=10,
                           color=PALETTE["vector_aware"], fontweight="bold")

        cycle_labels = ["baseline", "vector-aware"]
        cycle_values = [summary["baseline_sched_cycles"], summary["vector_aware_sched_cycles"]]
        colors = [PALETTE["baseline"], PALETTE["vector_aware"]]
        b3 = ax_cycles.bar(cycle_labels, cycle_values, color=colors)
        ax_cycles.yaxis.set_major_formatter(LABEL_FMT_M)
        ax_cycles.set_ylabel(T("sched_cycles_ylabel"))
        ax_cycles.set_title(T("sched_cycles_title"))
        _label_bars(ax_cycles, b3, [v / 1e6 for v in cycle_values], fmt="{:.1f}M")
        drop_cyc = (cycle_values[0] - cycle_values[1]) / cycle_values[0] * 100
        ax_cycles.text(0.5, max(cycle_values) * 1.02,
                       T("sched_cycles_drop_text").format(pct=drop_cyc),
                       ha="center", va="bottom", fontsize=10,
                       color=PALETTE["vector_aware"], fontweight="bold")

        fig.suptitle(T("sched_suptitle"), fontsize=14, fontweight="bold", y=1.00)
        fig.tight_layout(rect=[0, 0, 1, 0.94])
        _save(fig, "sched-compare")


# ---------------------------------------------------------------------------
# 图 4：per-hart PMU 计数
# ---------------------------------------------------------------------------
def make_pmu_figure(rows: list[dict]) -> None:
    harts = [f"hart{r['hart']}" for r in rows]
    metrics = [
        ("branch_misses",  0, PALETTE["baseline"]),
        ("icache_misses",  1, PALETTE["rvv"]),
        ("dcache_misses",  2, PALETTE["parallel"]),
        ("backend_stalls", 3, PALETTE["vector_aware"]),
    ]
    pmu_titles = T("pmu_titles")

    with plt.style.context(STYLE):
        _restore_rc_fonts()
        fig, axes = plt.subplots(2, 2, figsize=(13, 8), sharex=True)
        axes = axes.flatten()

        for ax, (key, title_idx, color) in zip(axes, metrics):
            values = [r[key] for r in rows]
            bars = ax.bar(harts, values, color=color)
            ax.set_yscale("log")
            ax.set_title(pmu_titles[title_idx], fontsize=12)
            ax.set_ylabel(T("pmu_ylabel"))
            for bar, v in zip(bars, values):
                ax.text(bar.get_x() + bar.get_width() / 2, v * 1.08,
                        f"{v:,}", ha="center", va="bottom", fontsize=9)

        fig.suptitle(T("pmu_suptitle"), fontsize=14, fontweight="bold", y=1.00)
        fig.tight_layout(rect=[0, 0, 1, 0.95])
        _save(fig, "pmu-per-hart")


# ---------------------------------------------------------------------------
def main() -> None:
    global LANG, OUT_DIR

    parser = argparse.ArgumentParser()
    parser.add_argument("--lang", choices=("zh", "en"), default="zh")
    args = parser.parse_args()
    LANG = args.lang

    if LANG == "en":
        OUT_DIR = ROOT / "report-assets" / "en"
        OUT_DIR.mkdir(parents=True, exist_ok=True)

    bench_lines = load_log_lines(BENCH_LOG_PATH)
    system_lines = load_log_lines(SYSTEM_LOG_PATH)
    bench_rows = parse_bench(bench_lines)
    sched_summary = parse_sched(system_lines)
    prof_rows = parse_prof(system_lines)

    make_bench_figure(bench_rows)
    make_bench_parallel_figure(bench_rows)
    make_sched_figure(sched_summary)
    make_pmu_figure(prof_rows)

    if LANG == "zh":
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

    print(f"OK — {LANG} 版 4 张图（SVG + PNG）已生成到 {OUT_DIR}")
    for n in ("bench-overview", "bench-parallel-cycles", "sched-compare", "pmu-per-hart"):
        for ext in (".svg", ".png"):
            print(f"  - {n}{ext}")


# 全局默认（main 里会重新赋值）
LANG = "zh"


if __name__ == "__main__":
    sys.exit(main())
