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

## 6. 模块三：HPC 运行时 API

当前状态：已完成共享 work-queue 版固定 worker pool、`hpc_parallel_for()`
/ `hpc_barrier()` / reduction / 统计 API 闭环，用户态可直接发起并行区间任务。

### 6.1 目标

在用户态提供一个轻量 HPC runtime，让用户程序能够表达并行计算任务，而不是
手动创建一堆固定 demo task。

### 6.2 用户态 API

当前用户态 API 为：

```c
uint64_t getcycle(void);
int hpc_parallel_for(int begin, int end, int grain,
                     void (*kernel)(int worker_id, int begin, int end,
                                    void *arg),
                     void *arg);
int hpc_barrier(void);
int hpc_reduce_sum_i32(const int *partials, int partial_count, int *result);
int hpc_set_policy(int policy);
int hpc_get_stats(struct hpc_stats *stats);
int hpc_get_task_stats(int task_id, struct hpc_task_stats *stats);
int hpc_runtime_set_worker_count(int worker_count);
int hpc_runtime_worker_count(void);
int hpc_runtime_wait_until_ready(void);
```

其中：

- `getcycle()` 用于性能计时。
- `hpc_parallel_for()` 用于提交一个 `[begin, end)` 并行区间，由 runtime
  按 `grain` 从共享 work queue 动态分块。
- kernel 回调额外收到 `worker_id`，便于把 partial sum 这类结果写到
  worker 私有槽位中。
- `hpc_barrier()` 等待所有 worker 完成。
- `hpc_reduce_sum_i32()` 用于在 launcher 侧汇总每个 worker 的 partial sum，
  支撑 dot product 这类归约任务。
- `hpc_set_policy()` 用于切换 baseline / vector-aware 调度策略。
- `hpc_get_stats()` 读取统计信息。
- `hpc_get_task_stats()` 读取每个任务的统计快照，支持调度分析。

### 6.3 内核支持

当前实现实际暴露的系统调用为：

```c
#define SYS_getcycle             4
#define SYS_stats_reset          5
#define SYS_stats_dump           6
#define SYS_sched_set_policy     7
#define SYS_sched_get_stats      8
#define SYS_sched_get_task_stats 9
```

worker 创建仍由内核启动阶段完成；用户态 runtime 通过共享状态和系统调用读取
策略/统计信息，而不是暴露完整的 `task_create/task_wait` ABI。

### 6.4 Worker Pool

当前实现采用固定大小常驻 worker pool：

- 系统启动时创建 `N = ACTIVE_HARTS - 1` 个 HPC worker，给 launcher
  保留一个 hart，避免所有 hart 都被常驻 worker 填满后，barrier/reduction
  阶段反过来拖慢提交者。
- `hpc_parallel_for()` 提交任务区间。
- 当前版本维护一个共享 dispatch 指针：
  - launcher 写入 `dispatch_next / dispatch_end / dispatch_grain`
  - worker 通过原子 `fetch_and_add()` 抢占下一个 chunk
  - 每个 worker 可以处理 0 个、1 个或多个 chunk
- 所有活跃 worker 完成后，launcher 通过 `hpc_barrier()` 继续推进。

这样比每次 benchmark 动态创建/销毁任务更稳定，也比早期“每 worker 固定一块”
更容易把负载尾部不均衡压平。

### 6.5 验收标准

- 用户态可以调用 `hpc_parallel_for()` 完成并行循环。
- 多 hart 都能参与 worker 执行。
- 能正确完成带归约的 kernel，例如 dot product。
- 能通过 `hpc_get_stats()` 输出 runtime 和调度统计。

### 6.6 当前实现说明

- 用户态 API 已落地：
  - `hpc_set_policy()`
  - `hpc_get_stats()`
  - `hpc_get_task_stats()`
  - `hpc_parallel_for()`
  - `hpc_barrier()`
  - `hpc_reduce_sum_i32()`
- 当前 worker pool 采用固定大小常驻 worker task。
- `TASK_USER_MODE=hpc` 在当前 8-hart QEMU 配置下会创建 7 个 HPC worker
  和一个 launcher。
- launcher 会等待所有 worker ready，再发起并行任务。
- HPC benchmark 模式默认不再挂 demo 软件定时器，减少与基准本身无关的噪声。
- 并行 kernel 回调现在带 `worker_id`，已用于 `dot` 的 per-worker partial
  reduction；由于调度已改为动态分块，同一 worker 多次回调时需要累加 partial。
- runtime 在发布新 generation 前后补了显式内存栅栏，避免 `kernel/arg`、
  dispatch 状态与 `generation` 在不同 hart 上出现发布顺序歧义。
- HPC 扩展把用户态 benchmark 调用链明显拉深；实测暴露出 1 KiB 用户任务栈
  已不足以覆盖 `task_hpc_launcher -> printf -> vsnprintf` 这类路径，因此
  当前已把用户任务栈统一上调到 4 KiB。
- 除了 `TASK_USER_MODE=hpc` 外，当前还提供 `TASK_USER_MODE=sched-compare`
  作为调度策略专用回归入口，用于在单次启动中直接对比 `baseline` 与
  `vector-aware` 的 mixed-switch 行为。
- 当前已通过最小 smoke test：

```text
hpc-smoke workers=7 participated=7 chunks=8 ... result=ok
```

## 7. 模块四：RVV 计算 kernel

当前状态：已完成五个 kernel：

- `vecadd`
  - `scalar`
  - `rvv`
  - `parallel-rvv`
- `saxpy`
  - `scalar`
  - `rvv`
  - `parallel-rvv`
- `stencil`
  - `scalar`
  - `rvv`
  - `parallel-rvv`
- `dot`
  - `scalar`
  - `rvv`
  - `parallel-rvv`
- `matvec`
  - `scalar`
  - `rvv`
  - `parallel-rvv`

### 7.1 目标

实现一组具有代表性的 HPC micro-kernel，每个 kernel 至少包含 scalar 与 RVV
两个版本，关键 kernel 再提供 parallel RVV 版本。

### 7.2 Kernel 列表

建议实现：

1. vecadd

   ```c
   C[i] = A[i] + B[i]
   ```

   主要验证连续访存和基本向量 load/store。

2. dot product

   ```c
   sum += A[i] * B[i]
   ```

   主要验证向量归约和多 hart reduction。

3. saxpy

   ```c
   Y[i] = alpha * X[i] + Y[i]
   ```

   主要验证乘加类计算。

4. 1D stencil

   ```c
   B[i] = A[i - 1] + A[i] + A[i + 1]
   ```

   主要验证内存访问模式和边界处理。

5. matrix-vector

   ```c
   Y[i] = sum_j A[i][j] * X[j]
   ```

   主要验证更接近实际 HPC 的循环嵌套与数据复用。

可选增强：

- 小规模 GEMM micro-kernel。
- blocked matrix-vector 或 blocked GEMM。

### 7.3 实现方式

可选两种路线：

1. RVV inline assembly
   - 控制力强。
   - 便于说明 `vsetvli`、`vle32.v`、`vse32.v`、`vadd.vv` 等指令。

2. RVV intrinsic
   - 可读性更好。
   - 依赖工具链头文件和支持情况。

课程实验中建议优先采用 inline assembly，避免 intrinsic 兼容性成为主要风险。

### 7.4 验收标准

- 每个 kernel 输出正确性校验结果。
- 至少三个 kernel 输出 scalar vs RVV 性能对比。
- 至少一个 kernel 输出 scalar vs RVV vs parallel RVV 对比。

### 7.5 当前结果

`TASK_USER_MODE=hpc` 的当前 QEMU 输出已经包含：

```text
kernel=vecadd variant=scalar ...
kernel=vecadd variant=rvv ...
kernel=vecadd variant=parallel-rvv ...
kernel=saxpy variant=scalar ...
kernel=saxpy variant=rvv ...
kernel=saxpy variant=parallel-rvv ...
kernel=stencil variant=scalar ...
kernel=stencil variant=rvv ...
kernel=stencil variant=parallel-rvv ...
kernel=dot variant=scalar ...
kernel=dot variant=rvv ...
kernel=dot variant=parallel-rvv ...
kernel=matvec variant=scalar ...
kernel=matvec variant=rvv ...
kernel=matvec variant=parallel-rvv ...
```

当前实测结果如下：

```text
hpc-smoke workers=7 participated=7 chunks=8 cycles=627000 vector_switches=0 vector_mixed_switches=0 result=ok
kernel=vecadd variant=scalar cycles=261000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=vecadd variant=rvv cycles=635000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=vecadd variant=parallel-rvv cycles=450000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
bench-summary kernel=vecadd n=4096 scalar_cycles=261000 rvv_cycles=635000 parallel_rvv_cycles=450000 speedup_rvv_milli=411 speedup_parallel_milli=580 result=ok
kernel=saxpy variant=scalar cycles=253000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=saxpy variant=rvv cycles=175000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=saxpy variant=parallel-rvv cycles=224000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
bench-summary kernel=saxpy n=4096 scalar_cycles=253000 rvv_cycles=175000 parallel_rvv_cycles=224000 speedup_rvv_milli=1445 speedup_parallel_milli=1129 result=ok
kernel=stencil variant=scalar cycles=158000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=stencil variant=rvv cycles=3118000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=stencil variant=parallel-rvv cycles=233000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
bench-summary kernel=stencil n=4096 scalar_cycles=158000 rvv_cycles=3118000 parallel_rvv_cycles=233000 speedup_rvv_milli=50 speedup_parallel_milli=678 result=ok
kernel=dot variant=scalar cycles=149000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=dot variant=rvv cycles=411000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=dot variant=parallel-rvv cycles=362000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
bench-summary kernel=dot n=4096 scalar_cycles=149000 rvv_cycles=411000 parallel_rvv_cycles=362000 speedup_rvv_milli=362 speedup_parallel_milli=411 result=ok
kernel=matvec variant=scalar cycles=3263000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=matvec variant=rvv cycles=2876000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
kernel=matvec variant=parallel-rvv cycles=622000 context_switches=0 vector_saves=3 vector_restores=0 scheduler_cycles=0 result=ok
bench-summary kernel=matvec n=256 scalar_cycles=3263000 rvv_cycles=2876000 parallel_rvv_cycles=622000 speedup_rvv_milli=1134 speedup_parallel_milli=5245 result=ok
```

正确性已经闭环。当前规模下：

- `saxpy` 已展示单 hart RVV 加速和多 hart parallel RVV 加速。
- `matvec` 已展示单 hart RVV 加速，并且 parallel RVV 进一步明显提速。
- `stencil` 的单 hart RVV 在当前实现下明显偏慢，但 `parallel-rvv` 仍优于 scalar。
- `vecadd` 与 `dot` 在当前数据规模和 QEMU 模型下更接近带宽/归约受限，不会稳定得到
  单 hart RVV 正收益。

这组结果更接近真实 HPC micro-benchmark：不同 kernel 的收益模式确实不同，而不是
所有 workload 都被包装成“RVV 一定更快”。

## 8. 模块五：性能剖析与对比

### 8.1 目标

让实验结果从“能运行”提升为“能分析”。HPC 方向必须有定量结果。

### 8.2 计时接口

新增 `rdcycle` 读取接口：

```c
static inline uint64_t rdcycle(void);
```

如果用户态无法直接读取 cycle，可通过系统调用：

```c
uint64_t getcycle(void);
```

需要注意 RV32 读取 64 位 cycle 时应采用 hi-lo-hi 方式避免撕裂。

### 8.3 指标

至少输出：

- kernel 名称
- 数据规模 `n`
- scalar cycles
- RVV cycles
- parallel RVV cycles
- RVV speedup
- parallel speedup
- context switches
- vector saves
- vector restores
- scheduler overhead cycles
- correctness result

当前实现采用稳定单行 summary：

```text
bench-summary kernel=matvec n=256 scalar_cycles=3263000 rvv_cycles=2876000
parallel_rvv_cycles=622000 speedup_rvv_milli=1134
speedup_parallel_milli=5245 result=ok
```

### 8.4 对比实验

建议至少做三组：

1. scalar baseline
2. single-hart RVV
3. multi-hart parallel RVV

如果实现了 vector-aware 调度，再增加：

4. baseline scheduling
5. vector-aware scheduling

### 8.5 验收标准

- 输出结果可复现实验过程。
- 所有 kernel 有正确性校验。
- 至少一个 workload 展示 RVV 加速。
- 至少一个 workload 展示多 hart 加速。
- 至少一个 workload 展示调度策略对 vector context switch 开销的影响。

当前状态：

- `saxpy` 与 `matvec` 已满足“single-hart RVV 展示加速”。
- `saxpy` 与 `matvec` 也满足“multi-hart parallel RVV 展示加速”。
- `stencil` 已补齐，说明当前原型不只覆盖纯点运算，也覆盖了邻域访问型 kernel。
- `vecadd` 与 `dot` 当前没有 RVV 单 hart 加速，说明 workload 已能区分不同 kernel
  的性能上界，而不是只输出一组“看起来都更快”的漂亮数字。
- 调度侧已有稳定记录：

```text
policy=vector-aware total_switches=16 vector_switches=16 vector_mixed_switches=0 scheduler_cycles=2999000 foreground_guard=ok
```

## 9. 建议实现顺序

### 阶段一：工具链与单任务 RVV bring-up

- 修改 `Makefile` 支持 RVV 构建。
- 写一个最小 RVV 指令测试。
- 在 QEMU 中确认不会触发 illegal instruction。
- 输出 `rvv smoke test: ok`。

### 阶段二：RVV kernel 单任务基准

- 实现 scalar 和 RVV 版 vecadd/dot/saxpy。
- 增加 `getcycle()`。
- 输出基本性能数据。

### 阶段三：向量上下文保存与恢复

- 扩展 task vector context。
- 在任务切换路径保存/恢复 RVV 状态。
- 做两个 RVV 任务抢占正确性测试。

### 阶段四：HPC runtime

- 实现 worker pool。
- 实现 `hpc_parallel_for()`。
- 实现 barrier/reduction。
- 跑 parallel dot 或 parallel vecadd。

### 阶段五：向量感知调度与统计

- 增加 vector task flag。
- 增加 context switch 和 vector switch 统计。
- 实现 baseline/vector-aware 策略切换。
- 完成最终 benchmark 表格。

## 10. 风险与边界

### 10.1 QEMU RVV 支持

当前 `task` 主线使用 `qemu-system-riscv64 -machine virt`。需要确认本地 QEMU
CPU 配置能运行 RVV。若默认 `virt` CPU 不支持 RVV，需要尝试：

```sh
qemu-system-riscv64 -machine virt -cpu max,v=true,vlen=128,elen=64 ...
```

如果 32 位 RVV 支持受限，可考虑两种回退：

- 保持内核 RV32，只做 RVV 汇编编译和 Spike/其他模拟器验证。
- 继续沿用当前主线的 RV64 开发路径，使用 `qemu-system-riscv64`。

### 10.2 VLEN 不确定

不同模拟器配置下 VLEN 可能不同。实验中可先固定 VLEN，后续再通过 `vsetvli`
动态适配每次处理元素数量。

### 10.3 向量上下文体积

RVV 上下文很大，eager save/restore 成本高。这个成本本身就是本题的研究点，
但实现时要避免把每次调度都做成不可控的大开销。可先 eager，后 lazy。

### 10.4 用户地址空间

当前 firstos 没有页表隔离和完整用户地址空间。系统调用直接访问用户缓冲区，
这是课程内核的既有简化。本实验先沿用该模型，不把虚拟内存作为目标。

### 10.5 完整 OpenMP 不作为目标

本实验实现的是轻量 HPC runtime，不追求完整 OpenMP 语义。重点是：

- 多 hart 工作分发
- barrier
- reduction
- RVV kernel
- 性能统计

## 11. 最终验收建议

最终报告和演示可以按以下结构组织：

1. RVV bring-up
   - 展示构建参数、QEMU CPU 配置、最小 RVV 测试输出。

2. 向量上下文正确性
   - 展示两个 RVV 任务在抢占下结果仍正确。
   - 对比关闭保存/恢复时的错误现象。

3. HPC runtime
   - 展示 `hpc_parallel_for()` 跑 dot 或 vecadd。
   - 展示多个 hart 参与执行。

4. Kernel 性能对比
   - 表格展示 scalar / RVV / parallel RVV。

5. 调度策略对比
   - 展示 baseline 与 vector-aware 的 vector switch 次数和总 cycles。

## 12. 预期成果

完成后，`task` 将从“教学 OS + 系统调用”扩展为：

- 支持 RVV 的 firstos。
- 能正确保存/恢复向量任务上下文。
- 能运行用户态 RVV kernel。
- 能通过轻量 HPC runtime 组织多 hart 并行计算。
- 能输出性能指标并分析调度开销。

这个选题相比普通 `exec/exit` 更贴近 HPC 背景，也更能体现系统软件综合实验的
深度：它不是单点功能，而是 ISA、OS、runtime、benchmark 和性能分析的组合。
