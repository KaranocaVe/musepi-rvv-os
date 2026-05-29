# MusePiPro

An educational RISC-V RV64/RVV operating system prototype that boots on a real
MUSE Pi Pro board based on the SpacemiT K1.

> Status: K1 real-board validated. QEMU is kept for smoke tests and regression
> work, but the project goal is hardware bring-up rather than emulator-only
> demos.

![MUSE Pi Pro board overview](./report-assets/muse-pi-pro-overview.webp)

## Overview

MusePiPro started as a course teaching kernel and evolved into a small but
coherent system prototype with:

- `S-mode + OpenSBI + U-Boot` boot flow
- SMP scheduling on RV64
- a Unix-lite process model with `waitpid`, `kill`, and reaping
- a system-wide `memfs`
- user programs stored as images and loaded at runtime
- RVV context management and vector-aware scheduling
- benchmark, profiler, and board-side evidence collection
- a reproducible K1 SD-card image build pipeline

The important point is not just that the kernel can run under QEMU. The current
project can build a dedicated SD image, boot directly on the K1 board, enter an
interactive shell, run user programs, and collect benchmark/profiler output on
real hardware.

## What Is In This Repository

This repository contains the final consolidated project tree. Some historical
documents still refer to `task/` because the code originally lived inside a
larger course workspace.

### Core capabilities

- **Boot and platform bring-up**
  S-mode trap flow, SBI timer/IPI usage, K1 platform parameters, and board boot
  integration.
- **Kernel runtime**
  trap handling, timer, PLIC, scheduler, process management, system calls, and
  file descriptors.
- **User-space execution**
  default shell, runtime-loaded user images, foreground/background behavior, and
  example programs.
- **RVV and HPC**
  RVV context switching, vector-aware scheduling, HPC runtime, benchmark
  service, and scheduler comparison workloads.
- **Performance analysis**
  PMU-style profiler, trace ring, per-hart counters, and board-log-driven
  analysis.
- **Board delivery**
  K1 boot environment, OpenSBI/U-Boot build flow, ext4 packing, GPT layout, and
  SD image generation.

## Repository Layout

- `Makefile`
  Main build entry for QEMU smoke tests, K1 packaging, formatting, and helper
  targets.
- `boot/`
  K1-specific boot environment templates.
- `build/docker/`
  Containerized build scripts for K1 OpenSBI and U-Boot artifacts.
- `docs/`
  Bring-up and architecture notes, especially K1 boot-chain documentation.
- `tools/`
  User-image generation, SD-image packaging, validation, and helper scripts.
- `third_party/`
  Vendored upstream sources used for K1 board delivery.
- `report-assets/`
  Images and generated figures used by the final report.
- `report-logs/`
  Selected real-board logs referenced by the final report.

## Quick Start

### Prerequisites

- LLVM/Clang toolchain with `clang`, `ld.lld`, `llvm-objcopy`, `llvm-objdump`
- `python3`
- `docker`
- `qemu-system-riscv64` for local smoke testing

The default build expects Homebrew-style LLVM paths on macOS. If your local
toolchain lives elsewhere, override the relevant variables in `make`.

### QEMU smoke test

```sh
make PLATFORM=qemu-virt-rv64 TOOLCHAIN=llvm run
```

This path is useful for fast iteration, scheduler/proc smoke tests, and general
regression checks.

### Build a K1 SD image

```sh
make PLATFORM=k1 TOOLCHAIN=llvm
```

The K1 default build produces a board-deployable SD image pipeline. Key outputs
are written under `out/k1/task-sd-image/`, including:

- `task-k1-sd.img`
- `task-k1-sd-manifest.json`
- generated bootfs/rootfs artifacts

For a direct packaging target, you can also run:

```sh
make PLATFORM=k1 TOOLCHAIN=llvm package-k1-task-sd
```

### Formatting

```sh
make fmt
```

## Documentation

- [`MusePiPro-Technical-Report.md`](./MusePiPro-Technical-Report.md)
  Final project report with architecture, board bring-up, benchmark analysis,
  and per-member contribution summary. The report is written in Chinese.
- [`REPORT.md`](./REPORT.md)
  Full course-lab history and original experiment-by-experiment record.
- [`docs/K1_BOOT_CHAIN.md`](./docs/K1_BOOT_CHAIN.md)
  K1 boot chain, board parameters, boot environment, SD image layout, and
  deployment notes.

## Real-Board Evidence

The repository includes report assets and selected logs used to support the
final claims:

- board photos in [`report-assets/`](./report-assets/)
- benchmark and profiler figures in [`report-assets/`](./report-assets/)
- selected serial logs in [`report-logs/`](./report-logs/)

Representative artifacts include:

- [`report-assets/bench-overview.png`](./report-assets/bench-overview.png)
- [`report-assets/pmu-per-hart.png`](./report-assets/pmu-per-hart.png)
- [`report-logs/serial-2026-05-28-170214.log`](./report-logs/serial-2026-05-28-170214.log)
- [`report-logs/serial-2026-05-28-225518.log`](./report-logs/serial-2026-05-28-225518.log)

## Current Scope and Limitations

MusePiPro is a teaching/research prototype, not a production operating system.
The current tree intentionally does not implement:

- ELF loading and relocation
- MMU-based process isolation
- persistent disk-backed filesystems
- a full POSIX shell environment
- general-purpose userland compatibility

The focus is on kernel evolution, runtime organization, RVV-aware scheduling,
board bring-up, and system-level performance analysis.

## Hardware Acknowledgement

The MUSE Pi Pro development board used for real-board validation was sponsored
by the deepin community.

## Third-Party Sources

Vendored third-party sources live under [`third_party/`](./third_party/). See
[`LICENSES/`](./LICENSES/) for the license texts included with this repository.
