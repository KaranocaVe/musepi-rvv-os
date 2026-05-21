# firstos-rvv：面向 RISC-V Vector Extension 的向量感知 HPC 运行时

## 1. 选题定位

本综合实验面向 RISC-V Vector Extension 和高性能计算场景，在现有
`task` 已经具备的 U-mode、系统调用、抢占式调度、SMP、自旋锁、
UART 输入输出和用户态库基础上，继续扩展一个“小型 HPC OS/runtime
子系统”。

本题的重点不是简单写几个向量化算子，而是回答一个更系统的问题：

> firstos 如何支持、调度、隔离和分析运行在 U-mode 下的向量计算任务？

因此，本实验围绕五个核心方向展开：

1. RVV 上下文管理
2. 向量感知调度器
3. HPC 运行时 API
4. RVV 计算 kernel
5. 性能剖析与对比

## 2. 现有基础

当前 `task` 已经完成以下基础能力：

- 多 hart 启动；当前主验证配置为 8-hart QEMU
  `qemu-system-riscv64 -smp 8 -cpu max,v=true,vlen=128,elen=64`。
- 抢占式调度，timer interrupt 和 software interrupt 都可以触发调度。
- `struct context` 保存通用寄存器、`pc`、`sstatus`，并通过 `sret` 切换任务。
- 任务可运行在 U-mode，并通过 `ecall` 进入系统调用。
- 已有 `gethid`、`write`、`read` 系统调用。
- 用户态已有最小 `printf`、`scanf`。
- 调度器已有优先级 ready queue、前台任务标志和 per-hart 当前任务状态。
- UART、timer、scheduler 等共享结构已有 spinlock 保护。

当前主线默认是 `RV64 + OpenSBI + S-mode`：

- `PLATFORM=qemu-virt-rv64` 是当前默认开发配置。
- trap / switch 已使用 `sstatus`、`sepc`、`sscratch`、`sret`。
- 对 K1 实板的 bring-up 也已经统一到 SBI/S-mode 假设，不再沿用 M-mode 直管机器态 CSR 的旧路线。

这些能力使本实验可以直接聚焦 RVV/HPC 支持，而不需要从零搭建内核。

## 3. 总体目标

实现一个可运行、可演示、可测量的 firstos-rvv 原型系统，要求：

- 支持 RVV 指令运行。
- 多任务抢占时，向量寄存器上下文不会互相污染。
- 调度器能够识别向量任务和普通任务，并统计向量上下文切换开销。
- 用户态提供轻量 HPC runtime API，用于启动并行计算任务。
- 提供 scalar、RVV、parallel RVV 三类 kernel 版本。
- 输出周期、吞吐、加速比、调度次数、向量上下文切换次数等指标。

最终演示应能通过 shell 或固定 workload 输出类似结果：

```text
firstos-rvv ready: harts=8, rvv=on

kernel=dot variant=scalar cycles=...
kernel=dot variant=rvv cycles=...
kernel=dot variant=parallel-rvv cycles=...
bench-summary kernel=dot n=4096 scalar_cycles=... rvv_cycles=...
parallel_rvv_cycles=... speedup_rvv_milli=...
speedup_parallel_milli=... result=ok
policy=vector-aware total_switches=... vector_switches=...
scheduler_cycles=... foreground_guard=ok
```

## 4. 模块一：RVV 上下文管理

当前状态：已完成首版实现并通过 QEMU 验证。

### 4.1 目标

让 firstos 正确支持使用向量寄存器的任务。即使多个 RVV 任务被定时器抢占，
每个任务恢复后仍能看到自己的向量寄存器状态。

### 4.2 主要工作

1. 构建参数扩展：
   - 将当前 `Makefile` 中的默认 `rv64ima_zicsr_zifencei` 扩展为支持 RVV
     的配置，例如 `rv64ima_zicsr_zifencei_v`、`rv64gcv` 或同等级等价组合。
   - 保持 `RV64` 主线优先，ABI 使用当前默认的 `lp64` 或在需要浮点时切到
     `lp64d`。
   - 增加可选开关，例如：

     ```make
     RVV ?= y
     ```

2. 启动阶段启用 Vector state：
   - 在 `start.S` / `switch_to()` 路径中设置并保留 `sstatus.VS`。
   - 需要确认当前 QEMU CPU 是否支持 RVV；不支持时应给出清晰输出或回退。

3. 设计向量上下文结构：

   ```c
   struct vector_context {
     reg_t vl;
     reg_t vtype;
     reg_t vstart;
     reg_t vcsr;
     uint8_t regs[RVV_CONTEXT_SIZE];
     uint32_t valid;
   };
   ```

   其中 `RVV_CONTEXT_SIZE` 取决于 VLEN。实验阶段可以先固定一个 QEMU
   可支持的 VLEN，再逐步抽象。

4. 保存和恢复向量寄存器：
   - 保存 `v0` 到 `v31`。
   - 保存 `vl`、`vtype`、`vstart`、`vcsr`。
   - 恢复时先恢复 `vtype/vl`，再恢复向量寄存器。

5. 将 vector context 挂到任务结构上：

   ```c
   struct task {
     struct context context;
     struct vector_context vcontext;
     uint32_t flags;
     ...
   };
   ```

6. 正确性测试：
   - 当前实现使用 9 个 RVV 任务压到 8 个 hart 上，强制同 hart 发生
     vector task 轮转。
   - 每个任务把不同模式的数据写入 `v0/v8/v16/v24`，经过多轮 `task_delay()`
     和抢占后再回读校验。
   - `RVV_CONTEXT_CORRUPT=n` 时，QEMU 日志可稳定得到
     `rvv-context-summary corruption_mode=off total_failures=0 result=ok`。
   - `RVV_CONTEXT_CORRUPT=y` 时，可稳定复现大面积污染和失败。

### 4.3 当前实现说明

- `Makefile` 已支持 `RVV=y` 和 `RVV_CONTEXT_CORRUPT=y`。
- `start.S` 在启动期把 `sstatus.VS` 置为 Initial，并在首次真实 `sret`
  前避免 boot context 提前打开全局中断。
- `context_layout.h` 已收敛为 RV64-only 契约，不再保留 RV32 分支。
- `struct context` 已改为“固定寄存器头 + `rvv_area` 指针”；
  向量保存区在运行时按 `vlenb` 分配，不再把 `VLEN=128 bit` 写死进
  `struct context`。
- `entry.S` 在 trap/save 和 `switch_to()`/restore 路径保存与恢复：
  `vl`、`vtype`、`vstart`、`vcsr` 和 `v0..v31`；whole-register 传输的
  步长由运行时探测到的 `vlenb` 决定。
- `vstart` 在 whole-register save/restore 前会先清零，避免部分传输。
- 启动 smoke test 已验证最小 RVV 指令流可用：
  `rvv smoke test: ok (vl=4, lane0=7, vlenb=...)`。

### 4.3 验收标准

- 单个 RVV 任务能够正常运行向量指令。
- 两个及以上 RVV 任务并发抢占运行时，结果稳定正确。
- 故意关闭 vector context save/restore 后，能够复现结果污染；重新打开后恢复正确。

## 5. 模块二：向量感知调度器

当前状态：已完成 baseline 与 vector-aware 两种策略、`sched-compare`
对比路径以及每任务统计导出。

### 5.1 目标

让调度器不仅知道“任务优先级”，还知道任务是否使用 RVV，以及向量上下文切换
带来的成本。这样可以展示 OS 面向 HPC workload 的调度优化思路。

### 5.2 任务属性

扩展任务 flag：

```c
#define TASK_FLAG_VECTOR        0x00000002U
#define TASK_FLAG_COMPUTE_BOUND 0x00000004U
#define TASK_FLAG_MEMORY_BOUND  0x00000008U
```

任务创建时可指定属性：

```c
task_create_with_flags(vec_task, priority, TASK_FLAG_VECTOR);
```

### 5.3 调度统计

为每个任务记录：

```c
struct task_stats {
  uint64_t run_cycles;
  uint32_t context_switches;
  uint32_t vector_saves;
  uint32_t vector_restores;
  uint32_t preemptions;
};
```

全局记录：

```c
struct scheduler_stats {
  uint32_t total_switches;
  uint32_t vector_switches;
  uint64_t scheduler_cycles;
};
```

### 5.4 调度策略

至少实现两种策略用于对比：

1. baseline policy
   - 沿用当前优先级 ready queue 和彩票式选择。
   - 每次切换 vector task 时保存/恢复向量上下文。

2. vector-aware policy
   - 尽量减少 vector task 与 scalar task 之间频繁交错。
   - 可采用简单策略：同一 hart 上若刚运行过 vector task，则优先继续选择
     vector task，以降低向量上下文切换次数。
   - 保留优先级语义，避免低优先级任务完全饿死。

   当前实现采用：
   - 每 hart 记录“上一个任务是否为 vector”和连续偏置次数。
   - 若上一任务为 vector，则优先在“最高就绪优先级往下 1 级”的窗口内
     继续挑选 vector task。
   - 设置连续偏置上限，避免长期把 scalar 任务压制在同一 hart 上。

可选增强：

- lazy vector context switching：
  - 只有真正执行过 RVV 指令的任务才分配并保存向量上下文。
  - scalar task 不承担向量上下文保存成本。

### 5.5 验收标准

- 能输出每个任务的运行次数、抢占次数、vector save/restore 次数。
- baseline 和 vector-aware 两种策略在相同 workload 下有可比较数据。
- vector-aware 策略应能减少向量上下文切换次数，或至少展示其调度行为差异。

### 5.6 当前对比结果

当前除了早期 smoke 日志外，已经补上独立的 `TASK_USER_MODE=sched-compare`
混合 workload：

- 9 个 RVV probe task，强制产生 vector task 之间的轮转
- 3 个普通 scalar 后台任务，制造 vector/scalar 混合切换
- 单次启动内依次执行 `baseline` 和 `vector-aware` 两个 phase
- phase 间通过 `hpc_set_policy()` 和 `stats_reset()` 切换策略并清空统计

当前实测日志如下：

```text
sched-compare-phase policy=baseline cycles=408359000 vector_switches=30 vector_mixed_switches=13 context_switches=32 scheduler_cycles=1663000 failures=0 result=ok
kernel=sched-compare variant=baseline cycles=408359000 context_switches=32 vector_saves=39 vector_restores=33 scheduler_cycles=1663000 result=ok
sched-compare-phase policy=vector-aware cycles=393610000 vector_switches=27 vector_mixed_switches=3 context_switches=32 scheduler_cycles=9722000 failures=0 result=ok
kernel=sched-compare variant=vector-aware cycles=393610000 context_switches=32 vector_saves=35 vector_restores=32 scheduler_cycles=9722000 result=ok
sched-compare-summary baseline_mixed=13 vector_aware_mixed=3 baseline_switches=30 vector_aware_switches=27 baseline_sched_cycles=1663000 vector_aware_sched_cycles=9722000 result=ok
```

这说明当前 `vector-aware` 策略至少在这组混合 workload 下，确实减少了
vector/scalar mixed switch，也减少了总的 vector switch 次数；同时这组对比
已经补上统一的 `kernel=sched-compare variant=...` contract 记录，便于后续和
HPC benchmark 一起做机读汇总。当前实现还会在两个 phase 结束后逐任务输出
`task-stats`，包含 `run_count/run_cycles/context_switches/preemptions/
vector_saves/vector_restores`，满足模块二的按任务验收口径。

