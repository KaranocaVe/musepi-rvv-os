<div align="center">

# MusePiPro 最终实验报告

**RISC-V RV64/RVV 教学型系统软件原型**

**实验平台**：MUSE Pi Pro（SpacemiT K1）  
**验证方式**：K1 实板上板验证  
**开发板支持**：deepin 社区赞助

![MUSE Pi Pro overview](./report-assets/muse-pi-pro-overview.webp)

</div>

---

## 摘要

本项目实现了一个面向 RV64/RVV 平台的教学型系统软件原型，其目标是在受控边界内，将基础教学内核演化为一个可交互、可装载用户程序、可进行向量计算并可开展性能观测的完整实验系统。系统以 `S-mode + OpenSBI` 为执行基础，围绕 shell、Unix-lite 进程模型、`memfs`、统一 `fd` ABI、程序镜像装载、RVV 上下文管理、向量感知调度和 PMU 风格 profiler 等模块展开设计，使用户程序能够按照“命令输入 - 程序文件定位 - 运行时装载 - 进程调度 - 结果回收”的路径完成闭环执行。

在实现策略上，项目没有直接引入 ELF、MMU、地址空间隔离和真实磁盘文件系统，而是采用受控的程序镜像格式与系统级内存文件系统，将实现重点集中在运行时组织、调度策略和系统级性能分析上。更重要的是，本项目的完成标准不是“在 QEMU 中把路径跑通”，而是形成能够真实上板的系统原型。为此，项目围绕 K1 实板完成了大量板级工程工作，包括将系统整体收敛到 `S-mode + OpenSBI + U-Boot` 启动链、把内核链接地址调整到 U-Boot 可稳定 handoff 的 `0x11000000` staging 区、保留并复用板载 UART 的启动配置以规避寄存器写挂死问题、构建 task 专用的 U-Boot/OpenSBI 产物与默认环境、重建 `bootfs/rootfs` 并拼装可直接写卡的 SD 镜像。基于 K1 实板的验证结果表明，系统已经能够稳定完成从 SD 卡启动到 shell 交互、程序执行、进程回收和性能观测的整机链路；RVV 单任务路径在多个 benchmark kernel 上获得稳定加速；`vector-aware` 调度策略能够降低混合切换与调度开销；`parallel-rvv` runtime 已具备稳定运行能力，并在较大粒度 workload 上表现出板级收益。总体而言，MusePiPro 已形成一个边界清晰、验证充分、真正完成 K1 实板落地的 RISC-V 教学型操作系统原型。

## 项目定位与演化脉络

### 从教学内核到系统原型

本项目的起点是一个典型的教学内核：它最早只需要完成最小启动、串口输出、内存分配和基础 trap 逻辑。但随着实验推进，系统逐步具备了以下能力：

- 从 M-mode 直管路径收敛到 `S-mode + OpenSBI`
- 从单 hart 演示推进到 `8 hart` SMP
- 从内核态函数演示推进到 U-mode 用户程序
- 从单一 task 模型推进到可阻塞、可回收的进程模型
- 从简单串口 I/O 推进到统一 `fd` ABI
- 从“直接调用函数跑 benchmark”推进到程序镜像加载执行
- 从 scalar benchmark 推进到 RVV、调度策略与 profiler

本阶段的重点转为：在教学内核基础上，将进程、shell、文件、程序装载、向量调度和性能分析组织为可验证的完整系统。

### 本阶段模块组合的技术原因

这一组合由子系统之间的依赖关系决定：

- 没有 shell，就缺少系统级统一交互入口，很多能力只能靠硬编码模式验证。
- 没有进程系统，`bench/hpc/schedcmp` 只能是“内核内部例程”，不能真正展示运行时与调度行为。
- 没有 `memfs`，程序文件化与 `fd` ABI 就没有实际落点，用户程序无法共享同一套 I/O 语义。
- 没有程序装载，用户程序将停留在编译期静态入口形态。
- 没有 RVV 上下文与调度统计，HPC 只能是算子演示，无法上升到操作系统层面的实验。

因此，当前系统的最终形态对应的问题是：如何在保持边界受控的前提下，使同一内核同时支撑交互式使用、程序运行、向量计算和性能分析。

## 系统目标与边界

### 项目目标

当前系统的目标可以概括为四点：

1. **可启动**：能够从 K1 实板 SD 卡完整启动，形成稳定 boot chain。
2. **可交互**：默认进入 shell，能执行命令、管理进程、读写文件。
3. **可运行**：用户程序以文件形式存在，装入内存后按镜像入口执行。
4. **可测量**：HPC workload、调度策略和 profiler 输出都能在板上直接观察。

### 明确不做的部分

当前版本显式不做以下内容：

- ELF 装载与重定位
- 地址空间隔离、页表切换、用户虚拟内存
- 持久化磁盘文件系统
- 权限位、硬链接、软链接、设备节点
- shell 管道、重定向、作业控制
- 通用用户态生态兼容

因此，当前系统的定位是围绕内核演化、运行时设计和 RVV/HPC 实验构造的原型系统。

## `task/` 工程结构与代码组织

当前项目的主体清晰集中在 `task/` 目录中。就工程组织而言，代码已经基本形成按子系统切分的结构，而不是把主要逻辑集中在单一入口文件中。

当前比较关键的模块大致可以分成以下几类：

- 启动与平台：`start.S`、`kernel.c`、`platform.h`、`boot/`、`docs/K1_BOOT_CHAIN.md`
- 调度与上下文：`sched.c`、`entry.S`、`context_layout.h`
- 进程与文件：`proc.c`、`memfs.c`
- 系统调用与用户库：`syscall.c`、`usys.S`、`userlib.c`、`user_api.h`
- 用户空间总控：`user_boot.c`、`shell.c`、`user_programs.c`
- 程序镜像与运行时：`prog_image.h`、各类 `userprog_*.c`
- HPC 与 profiling：`hpc_runtime.c`、`hpc_service.c`、`schedcmp_service.c`、`prof.c`
- 板级构建与镜像：`Makefile`、`build/docker/`、`tools/k1_sd_image_builder/`

从工程组织看，当前结构具备两个直接特征。其一，职责已经可以在目录和文件层面识别，例如 shell 逻辑集中在 `shell.c`，程序装载逻辑集中在 `proc.c` 与 `user_programs.c`。其二，板级构建链与系统主体已经分离，K1 SD 镜像构建使用独立产物目录和 manifest。

与此同时，工程仍存在若干技术债。较典型的问题是部分 runtime 语义仍在 `userprog_*`、`hpc_service.c` 与 kernel service 之间切换，说明用户态/内核态分层仍可继续处理。

## 系统总体架构

图 1 展示了当前系统的总体结构。

```mermaid
flowchart TD
    A["BootROM"] --> B["FSBL"]
    B --> C["OpenSBI"]
    C --> D["U-Boot"]
    D --> E["os.bin @ 0x11000000"]

    E --> F["Kernel Core"]
    F --> F1["trap / syscall / timer / PLIC"]
    F --> F2["SMP scheduler"]
    F --> F3["proc / fd / waitpid / kill"]
    F --> F4["memfs"]
    F --> F5["RVV context management"]
    F --> F6["profiler / PMU / trace ring"]

    F3 --> G["Shell(pid=1)"]
    F4 --> H["/bin program images"]
    H --> I["load image -> allocate memory -> entry_pc"]
    I --> J["User processes"]

    J --> K["echo / spin / cat / writefile"]
    J --> L["bench / hpc / schedcmp"]
    F6 --> M["board log / metrics / diagnosis"]
```

该结构包含两个关键关系。其一，shell 是默认用户空间入口，负责接收输入、展示 prompt、管理前台命令并通过 `spawn()` 发起程序执行。其二，`memfs`、程序镜像与进程系统形成统一执行路径：程序镜像写入 `/bin` 后，由 shell 发起装载请求，进程系统再从 `memfs` 读取镜像内容并建立可调度进程。

### 一条完整执行链：从命令行到程序退出

为了更具体地理解这个系统，可以看一条完整的“用户输入 -> 系统执行 -> 程序退出”的路径：

1. 用户在 shell 中输入 `run /bin/hpc`
2. `read_line()` 通过 console edit 子系统收集整行输入
3. shell 分词后调用 `spawn("/bin/hpc", ...)`
4. 系统调用层进入 `sys_spawn()`
5. `user_spawn_program()` 根据名字或路径查到 `/bin/hpc`
6. `proc_spawn_image()` 从当前进程 `cwd` 解析路径，调用 `proc_load_image()`
7. `proc_load_image()` 读取 `prog_image_header`，`kmalloc(memory_size)`，复制镜像内容，计算 `entry_pc`
8. 调度器创建新的 task 槽位，并为其绑定 proc slot、`pid/ppid/fd/cwd/argv`
9. 新进程进入 `READY`，等待调度
10. 调度器选中该进程后切换到用户态入口执行
11. 程序内部再通过 `hpc_runtime`、`hpc_parallel_for`、系统调用和 profiler 输出完成工作
12. 程序正常返回或显式 `proc_exit(status)`，进入 zombie
13. shell 通过 `wait`/`waitpid()` 回收退出状态并释放进程槽位

这条路径表明，当前系统已经具备从命令输入、程序装载、进程调度到退出回收的完整运行时闭环。

## 启动链与板级部署

### K1 启动链

当前 K1 路线已经完全收敛到“构建专用 SD 卡镜像并直接从 SD 启动”。根据保留下来的板级文档与最新实板日志，启动链为：

```text
BootROM -> FSBL -> OpenSBI -> U-Boot -> os.bin
```

本项目用于实板验证的 `MUSE-Pi-Pro` 开发板由 deepin 社区赞助提供。

最新有效启动日志中可以看到：

```text
U-Boot SPL 2022.10spacemit-ga19b9cb1 (May 28 2026 - 08:39:52 +0000)
U-Boot 2022.10spacemit-ga19b9cb1 (May 28 2026 - 08:39:52 +0000)
CPU:   rv64imafdcv
Model: spacemit k1-x MUSE-Pi-Pro board
## Starting application at 0x11000000 ...
```

上述日志体现以下三点：

1. 当前板级路径已经不依赖外部 Linux rootfs 来“代替系统完成剩余工作”。
2. K1 平台提供 RV64 + RVV 硬件能力，向量相关路径基于真实硬件运行。
3. `os.bin` 以固定地址 `0x11000000` 起跳，当前 U-Boot handoff 与内核链接策略已经对齐。

为了把系统真正带到这块板子上运行，项目在板级 bring-up 上做了多项非平凡改造，而不是只把 QEMU 配置平移过来：

1. 启动语义重构：放弃早期“在现有 Linux bootfs 上追加 overlay”的思路，改为围绕 `BootROM -> FSBL -> OpenSBI -> U-Boot -> os.bin` 重建专用启动链，并把默认启动入口统一切到 MusePiOS。
2. 装载地址重定：针对 K1 上 `bootelf` 对高地址 `PT_LOAD` 不稳定的问题，将 K1 默认链接与装载地址收敛到 `0x11000000`，并允许通过 `RAM_BASE_OVERRIDE` 继续实验其他 staging 区。
3. 板级外设适配：根据实板探测结果重写平台参数，明确使用 K1 的 UART/PLIC/CLINT/timebase；其中 UART 初始化保留 U-Boot 已设置好的串口配置，避免在 S-mode 下写 IER 导致总线挂死。
4. 专用 bootloader 产物：在仓库中直接构建 task 专用的 U-Boot 与 OpenSBI 产物，生成专用 env，使 `bootcmd`、`autoboot`、`mmc_boot` 默认进入 MusePiOS，而不是回落到板载 Linux。
5. 交付物重建：重建 `bootfs/rootfs`、拼装 raw bootloader 区、GPT 和分区镜像，最终产出可直接写卡启动的 `task-k1-sd.img`，把“能运行”变成“可交付、可复现上板”。

图 2 展示了本次实验使用的 `MUSE-Pi-Pro` 实板正面，图 3 展示了实板接线与调试环境。

![MUSE Pi Pro board front](./report-assets/k1-board-front.jpeg)

![MUSE Pi Pro board setup](./report-assets/k1-board-setup.jpeg)

### 板级镜像产物

根据 `out/k1/task-sd-image/task-k1-sd-manifest.json`，最终 SD 镜像关键信息如下：

- 镜像路径：`out/k1/task-sd-image/task-k1-sd.img`
- 镜像大小：`536870912` 字节
- `sha256`：`715369700e4f292964a659092a022a62e7b8920e46b666f60534f0e65ed4b0a6`
- bootfs label：`boot`
- rootfs label：`root`

由此可见，项目已经形成完整的板级交付物。

## 内核启动与运行时初始化

内核主入口位于 `start_kernel()`。从实现可以看出，主 hart 启动阶段完成以下步骤：

1. 初始化 UART 与控制台
2. 初始化堆分配器
3. 初始化 trap
4. 初始化 RVV 运行时元数据
5. 初始化 profiler
6. 初始化 scheduler
7. 初始化 timer 与 PLIC
8. 执行 RVV smoke test
9. 进入 `os_main()` 组装用户空间环境
10. 拉起次级 hart，进入统一调度路径

下列日志反映了系统进入可用状态后的关键初始化结果：

```text
Hello, World!
rvv smoke test: ok (vl=4, lane0=7, vlenb=32)
firstos-rvv ready profile=qemu-k1-aligned-int harts=8 rvv=on mode=shell policy=baseline
shell armed profile=qemu-k1-aligned-int mode=shell prompt=on memfs=on
MusePi shell ready
secondary hart online hart=3
secondary hart online hart=2
secondary hart online hart=7
secondary hart online hart=1
```

日志表明，除内核启动外，RVV、用户空间、shell 和 SMP 也已经进入工作状态。

## 用户空间总控与默认启动模式

当前系统支持多种 `TASK_USER_MODE`，但默认行为已经明确收口为：

- `shell`
- `legacy` / `interactive` 映射到 `shell`
- `benchmark`
- `hpc`
- `sched-compare`

其中 `shell` 为默认模式。采用该模式后，进程管理、程序装载、`memfs`、命令交互和 profiler 等能力可以通过统一入口展示；`benchmark`、`hpc` 和 `sched-compare` 则保留为专用模式，用于直接执行相应工作负载。

## 进程模型：从 task 到 Unix-lite process

### 为什么要从 task 演化成 process

教学内核早期的 task 模型更像是“调度器中的运行槽位”。它适合跑固定入口函数，但不适合表达完整的用户程序生命周期：

- 没有独立的 `pid/ppid`
- 没有退出状态
- 没有父子进程关系
- 没有 `waitpid()` 与 zombie 回收
- 没有每进程 `cwd`
- 没有每进程 `fd` 表

一旦系统要支持 shell、程序装载、后台 workload 和可回收命令执行，task 模型就必须扩成 process 模型。

### 当前进程状态与元数据

当前系统固定支持以下状态：

- `PROC_STATE_UNUSED`
- `PROC_STATE_READY`
- `PROC_STATE_RUNNING`
- `PROC_STATE_BLOCKED`
- `PROC_STATE_ZOMBIE`

每个进程持有：

- `pid`
- `ppid`
- `task_index`
- `exit_status`
- `kill_pending`
- `wait_target_pid`
- `wait_result_pid`
- `wait_result_status`
- `cwd_inode`
- `argc`
- `argv` 拷贝区
- `image_ref`
- `fd table`

这些字段使进程槽位具备独立的用户程序执行语义。

### waitpid 的阻塞/唤醒闭环

`waitpid()` 采用内核阻塞与唤醒机制，而非用户态忙等轮询：

1. 父进程调用 `waitpid(pid, &status)`
2. 若目标子进程尚未退出，则父进程记录 `wait_target_pid` 与 `wait_status_ptr`
3. 父进程状态被设置为 `PROC_STATE_BLOCKED`
4. 调度器切走该进程
5. 子进程退出时进入 `PROC_STATE_ZOMBIE`
6. 内核在退出路径中检查其父进程是否正等待该子进程
7. 若命中，则回填结果、回收 zombie，并通过 `sched_resume_blocked_syscall_locked()` 直接唤醒父进程

因此，`waitpid()` 已经形成“内核阻塞 -> 子进程退出 -> 内核唤醒 -> 父进程继续执行”的完整闭环。

### kill 与 reparent

当前 `kill(pid)` 对 `READY/BLOCKED` 进程可以直接收敛到退出；对正在运行的进程，则通过 `kill_pending` 在 trap/schedule 边界生效。父进程退出时，子进程会 reparent 到 init，也就是当前的 shell（`pid=1`）。

当前进程系统已经具备完整的生命周期语义：

- `spawn`
- `run`
- `wait`
- `kill`
- `exit`
- `zombie`
- `reap`
- `reparent`

这构成了当前系统中较为完整的 Unix-lite 进程模型。

## fd ABI 与 shell 交互体验

### 统一 ABI 的意义

项目中一个重要的收口动作，是彻底放弃旧的两参数 `read(buf,count)` / `write(buf,count)` 形式，统一迁移到 Unix 风格：

```c
int read(int fd, char *buf, unsigned int count);
int write(int fd, const char *buf, unsigned int count);
```

这一 ABI 变更统一了用户空间的 I/O 模型：

- shell 命令走 `fd`
- memfs 文件走 `fd`
- 控制台输出走 `fd`
- 用户程序也走 `fd`
- `cat`、`writefile` 不再需要特殊接口

统一后的 ABI 使 shell 内建命令和普通用户程序共享同一套 I/O 语义。

### shell 的角色

当前 shell 负责：

- 显示 banner
- 展示 `cwd` 感知的 prompt
- 接收整行输入
- 基于空白分词
- 执行内建命令
- 通过 `spawn()` 运行外部程序

支持的命令已经覆盖了三类能力：

- 进程管理：`help`、`ps`、`run`、`wait`、`kill`、`exit`
- 文件系统：`ls`、`cd`、`pwd`、`cat`、`write`、`touch`、`rm`、`mkdir`
- 系统/HPC：`clear`、`stats`、`prof`、`policy`、`bench`、`hpc`、`schedcmp`

### shell 体验细节

当前 shell 实现了以下交互细节：

- Backspace
- `Ctrl-U` 清空整行
- `Ctrl-W` 擦除单词
- `Ctrl-L` 清屏
- 动态 redraw
- 基于 `cwd` 的 prompt

对应提示也已经直接写入启动 banner：

```text
MusePi shell ready
type 'help' for commands
editing: Backspace, Ctrl-U clear line, Ctrl-W erase word, Ctrl-L clear
```

这些功能使 shell 能够承担默认系统入口的角色。

## memfs：为什么必须是系统级能力

`memfs` 的引入主要服务于两个系统级需求：

1. shell 和普通用户程序要共享统一 `fd` 语义
2. 用户程序要以文件镜像形式存在并被装载执行

因此，`memfs` 被设计为系统级能力，而不是 shell 内部的数据结构。

当前 `memfs` 支持：

- 根目录 `/`
- 相对路径与绝对路径
- `.` 与 `..`
- `cwd`
- 普通文件
- 目录
- `open/read/write/lseek/readdir/stat`

它采用的是简化但清晰的结构：

- 固定上限 inode 表
- 目录子项数组
- 堆分配文件数据缓冲
- 每进程 `fd` 表引用 open file 状态

为支持程序镜像存储，单文件上限已经扩展至 `32768` 字节。因此，`memfs` 在当前系统中同时承担普通文件系统和程序仓库两种角色。

## 程序镜像：程序是文件，装入内存再执行

### 从“假入口”走向“真实镜像装载”

本阶段的重要改动之一，是将 `bench/hpc/schedcmp` 等用户程序从静态入口模式迁移为程序镜像装载执行模式。

现在，用户程序的静态嵌入方式是：

1. 编译出程序镜像 blob
2. 启动时由 `user_program_create_images()` 写入 `memfs:/bin/*`
3. shell 通过 `spawn("/bin/xxx")` 请求执行
4. 内核调用 `proc_load_image()` 读取镜像头
5. `kmalloc(memory_size)` 分配新内存
6. 把镜像内容读入这块内存
7. 用 `entry_offset` 计算 `entry_pc`
8. 创建新的 task 槽并从该 PC 起跳

图 4 展示了这一路径。

```mermaid
flowchart LR
    A["编译期嵌入的程序 blob"] --> B["user_program_create_images()"]
    B --> C["写入 memfs:/bin/*"]
    C --> D["shell: spawn('/bin/xxx')"]
    D --> E["proc_load_image()"]
    E --> F["读取 prog_image_header"]
    F --> G["kmalloc(memory_size)"]
    G --> H["复制 image bytes"]
    H --> I["entry_pc = image_base + entry_offset"]
    I --> J["task_create_slot_from_pc_suspended()"]
    J --> K["进程进入 READY/RUNNING"]
```

### 为什么它不是 ELF

当前程序镜像头是项目自定义的：

```c
struct prog_image_header {
  uint32_t magic;
  uint16_t version;
  uint16_t flags;
  uint32_t entry_offset;
  uint32_t image_size;
  uint32_t memory_size;
};
```

当前系统已经实现“程序装入内存再执行”，但尚不属于 ELF loader，原因在于它没有处理：

- ELF header/program header
- 段装载
- 重定位
- 解释器
- 地址空间布局
- 符号/重定位协同

因此，更准确的描述是：当前系统采用自定义镜像格式的内存装载执行模型。

### spawn_self_image_offset 的意义

HPC worker 并不重新从 `/bin/hpc` 装载完整镜像，而是通过 `spawn_self_image_offset()` 复用当前进程镜像中的代码映像，并使用偏移计算 worker 入口。这一机制体现了镜像共享和 worker 派生的运行时设计。

## 调度器：从普通抢占到向量感知

### 调度器的基础职责

当前调度器承担以下职责：

- 多优先级 ready queue
- 多 hart 当前任务状态
- timer 驱动抢占
- 任务阻塞与唤醒
- 统计 context switch / preemption
- RVV 状态相关决策

因此，调度器同时承担运行控制与统计观测两类功能。

### RVV 上下文管理

RVV 支持的关键问题在于：多个向量任务在抢占和跨 hart 调度场景下，能否保持寄存器状态隔离。

当前系统的设计要点是：

- 向量状态不内嵌在 `struct context` 中
- `context` 只保存 `rvv_area` 指针
- 运行时探测 `vlenb`
- 根据 `vlenb` 动态计算保存区大小
- 通过 `SSTATUS.VS` 管理向量状态开关

这种设计避免将固定 `VLEN` 假设硬编码到核心上下文结构中，从而适应 K1 平台的变长向量语义。

### vector-aware 调度策略

当前调度器实现了两种策略：

- `baseline`
- `vector-aware`

`vector-aware` 的基本策略是：在上一轮执行向量任务后，优先在高优先级窗口中继续选择向量任务，以减少向量/标量频繁交错带来的上下文保存与恢复成本。

该策略的效果通过以下统计字段进行度量：

- `vector_switches`
- `vector_mixed_switches`
- `vector_affinity_hits`
- `scheduler_cycles`
- 每任务 `vector_saves` / `vector_restores`

因此，系统不仅可以切换调度策略，也可以对策略效果进行定量比较。

## HPC runtime

### 运行时而非单一 benchmark 的原因

当前实现并非仅包含若干 RVV 算子版本，而是已经形成以下运行时结构：

- 可统一调起的 benchmark/hpc 程序
- worker runtime
- 并行任务分发接口 `hpc_parallel_for`
- barrier 与 reduce
- scalar / rvv / parallel-rvv 三组对照
- benchmark contract lines
- 调度/向量统计回流

这些组成部分使算子执行被纳入统一的操作系统与运行时语义中。

### runtime 结构

当前 `hpc_runtime` 保存：

- active generation
- active workers
- ready/completed workers
- dispatch range
- dispatch grain
- kernel function pointer
- worker slots

worker 在后台轮询 generation，拿到任务后运行对应 chunk，完成后更新 `done_generation` 与 `completed_workers`。这一实现较为简化，但足以支撑并行 RVV workload 的分发与同步。

### hpc 程序包含了什么

当前 `/bin/hpc` 程序集成了以下五类 workload：

- `vecadd`
- `saxpy`
- `stencil`
- `dot`
- `matvec`

每类 workload 都会分别跑：

- scalar
- rvv
- parallel-rvv

并通过统一 contract 输出：

- 单次 contract line
- sample line
- summary line
- benchmark table line

统一 contract 输出使 HPC 结果既可人工阅读，也可由验证工具和报告脚本稳定提取。

## Profiling：从 cycle 计时到 PMU 风格观测

### profiler 的目标

当前 profiler 的目标集中在以下三个问题：

1. 系统到底在哪些 hart 上忙？
2. 调度事件在时间线上如何发生？
3. 能不能把几类稳定的 PMU 风格硬件事件收进统一输出？

围绕这个目标，当前 profiler 已经具备：

- `rdcycle`
- `instret`
- `hpmcounter3..6`
- per-hart 累积计数
- PC sample bucket
- trace ring
- `prof show` 与 `prof trace`

### 当前 profiler 已经做到什么

它已经能回答以下问题：

- 哪个 hart 在当前 workload 下更忙
- 后端停顿是否显著高于分支/缓存失配
- 调度事件是否主要由 timer 触发
- 某段用户代码是否在持续占据前台执行

但它还不能稳定回答：

- 慢的是哪个函数
- 具体是哪段循环最热
- 哪个程序符号对应哪个热点 PC

因此，报告需要明确保留 `symbol=unknown` 这一局限，而不将当前 profiler 描述为已经完成函数级归因。

## 实验环境与方法

### 为什么最终结论以实板为准

QEMU 在当前项目中仍然有价值，但主要体现在：

- 轻量 smoke test
- 基础功能验证
- 早期内核 bring-up
- 非板级环境下的快速回归

而最终实验结论必须以 K1 实板为准，原因在于：

- RVV 性能行为依赖真实硬件
- PMU 风格事件计数依赖真实板级环境
- 调度时序与串口交互在板上更接近最终交付
- shell、程序装载、HPC 与 profiler 的最终目标本来就是板级可用

### 数据来源

本报告主要引用三类证据文件：

- 系统级实板串口日志：`report-logs/serial-2026-05-28-170214.log`
- HPC 实板 benchmark 日志：`report-logs/serial-2026-05-28-225518.log`
- SD 镜像 manifest：`out/k1/task-sd-image/task-k1-sd-manifest.json`

数据处理规则是：

- 不改原始日志，只在读取时剔除 NUL 字节和交互回显噪声
- benchmark 图与并行结论使用 HPC 实板 benchmark 日志
- 调度对比使用系统级日志中的 `sched-compare-summary`
- profiler 图使用系统级日志中 `prof reset` 后第一组 `prof-hart`

## 板级验证结果

### shell、进程与 memfs

当前板级 shell 已经稳定进入：

```text
[/] musepi$ 
```

`ps` 显示 shell 是当前 init：

```text
pid  ppid state   prio flags exit name
1    0    run     8    0x01 0    shell
```

文件系统交互链路已经完整跑通：

```text
[/] musepi$ pwd
/
[/] musepi$ mkdir /qa-final
[/] musepi$ cd /qa-final
[/qa-final] musepi$ touch a
[/qa-final] musepi$ write a hello-final
[/qa-final] musepi$ cat a
hello-final
[/qa-final] musepi$ write b world-final
[/qa-final] musepi$ cat /qa-final/b
world-final
```

上述结果表明，`cwd`、相对路径、绝对路径和 `fd` 文件访问已经在实板上验证通过。

### 用户程序作为文件执行

以下板级结果验证了普通用户程序经由 `fd` API 使用 `memfs` 的路径：

```text
[/] musepi$ run /bin/writefile /demo-final abc-final
spawned pid=2 program=/bin/writefile
[/] musepi$ wait
wait pid=2 status=0
[/] musepi$ run /bin/cat /demo-final
spawned pid=3 program=/bin/cat
abc-final
[/] musepi$ wait
wait pid=3 status=0
```

这组结果表明，文件系统访问并非 shell 特权路径，而是系统级共享能力。

### 进程生命周期

进程生命周期验证结果如下：

```text
[/] musepi$ run /bin/spin 10000000
spawned pid=5 program=/bin/spin
[/] musepi$ ps
pid  ppid state   prio flags exit name
1    0    run     8    0x01 0    shell
5    1    run     4    0x00 0    spin
[/] musepi$ kill 5
[/] musepi$ wait 5
wait pid=5 status=0
```

结果表明，`spawn -> run -> kill -> exit -> zombie -> waitpid -> reap` 路径已经可用。

## 性能实验结果

### HPC benchmark 总览

图 5 展示了 K1 实板 benchmark 对比结果。图中同时给出三组实现：

- `scalar`
- `rvv`
- `parallel-rvv`

![HPC benchmark overview](./report-assets/bench-overview.png)

其中 benchmark 图采用 `/bin/hpc` 的实板 benchmark 日志，原始汇总行为如下：

```text
benchmark-table kernel=vecadd aggregation=median scalar=30888 rvv=15592 parallel_rvv=73776 speedup_rvv_milli=1981 speedup_parallel_milli=418
benchmark-table kernel=saxpy aggregation=median scalar=62030 rvv=16883 parallel_rvv=66569 speedup_rvv_milli=3674 speedup_parallel_milli=931
benchmark-table kernel=stencil aggregation=median scalar=60793 rvv=14911 parallel_rvv=76524 speedup_rvv_milli=4077 speedup_parallel_milli=794
benchmark-table kernel=dot aggregation=median scalar=43868 rvv=20142 parallel_rvv=74886 speedup_rvv_milli=2177 speedup_parallel_milli=585
benchmark-table kernel=matvec aggregation=median scalar=1336772 rvv=532849 parallel_rvv=113751 speedup_rvv_milli=2508 speedup_parallel_milli=11751
```

从这组数据可归纳出三点。

第一，RVV 单任务路径仍然呈现稳定加速：

- `vecadd`：约 `1.98x`
- `saxpy`：约 `3.67x`
- `stencil`：约 `4.08x`
- `dot`：约 `2.18x`
- `matvec`：约 `2.51x`

第二，`parallel-rvv` 已经形成稳定的系统级执行路径：

- benchmark 可以完整执行并输出一致的 contract 行
- worker 数量与调度切换统计保持稳定
- sample 数据没有出现溢出或明显异常值

这说明当前并行 runtime 已经能够稳定驱动多 hart 执行，而不是停留在单任务向量化演示层面。

第三，`parallel-rvv` 的收益具有明显 workload 依赖性：

- 对 `vecadd/saxpy/stencil/dot`，并行版仍明显慢于单任务 RVV，且也慢于 scalar
- 对 `matvec`，并行版已经明显优于 `rvv` 和 `scalar`

这意味着当前系统已经出现“并行 RVV 在大粒度 workload 上成立”的正面证据，但并未达到“所有 kernel 都适合并行”的阶段。

以 `matvec` 为例，原始 sample 行为如下：

```text
bench-samples kernel=matvec variant=parallel-rvv warmup=1 samples=5 c=89020,113751,133792 ctx=2,2,2 vs=0,0,0 vr=0,0,0 sc=153714,178916,178229 result=ok
```

而对短 kernel，调度、唤醒、同步和收尾成本仍占主导。例如：

```text
bench-samples kernel=saxpy variant=parallel-rvv warmup=1 samples=5 c=59949,66569,109113 ctx=2,2,2 vs=0,0,0 vr=0,0,0 sc=128667,142857,157517 result=ok
```

因此，当前 HPC 部分可以更准确地概括为：

- 向量化单任务 kernel 已经完成并稳定有效
- 并行 runtime 已经具备稳定执行能力，但性能仍依赖 workload 粒度
- `parallel-rvv` 已在 `matvec` 这类较大粒度 workload 上出现板级优势
- 对短 kernel，并行路径仍需继续压缩固定开销

### 向量感知调度效果

图 6 展示了 `sched-compare-summary` 的对比结果。

![Scheduler comparison](./report-assets/sched-compare.png)

原始汇总行为：

```text
sched-compare-summary baseline_mixed=831 vector_aware_mixed=224 baseline_switches=2412 vector_aware_switches=1094 baseline_affinity_hits=0 vector_aware_affinity_hits=0 baseline_sched_cycles=25004364 vector_aware_sched_cycles=16968192 result=ok
```

由此计算可得：

- 混合切换下降约 `73.0%`
- 向量切换下降约 `54.6%`
- 调度器周期下降约 `32.1%`

这些数据表明，`vector-aware` 在当前混合 workload 上已经产生可量化的调度收益。

### profiler 与 PMU 风格计数

图 7 展示 `prof reset` 后第一组 `prof-hart` 数据。

![Per-hart PMU counters](./report-assets/pmu-per-hart.png)

由于 `backend_stalls` 的量级远高于分支与缓存相关事件，图中将其拆分为独立子图。对应原始日志如下：

```text
prof-hart hart=0 samples=4 cycles=479999515 instret=479966110 branch_misses=46 backend_stalls=32513 icache_misses=16 dcache_misses=87 result=ok
prof-hart hart=1 samples=4 cycles=479995092 instret=479929817 branch_misses=31 backend_stalls=30152 icache_misses=12 dcache_misses=278 result=ok
prof-hart hart=2 samples=4 cycles=479999515 instret=479954257 branch_misses=29 backend_stalls=33703 icache_misses=5 dcache_misses=235 result=ok
prof-hart hart=3 samples=4 cycles=479991525 instret=479954751 branch_misses=27 backend_stalls=28973 icache_misses=14 dcache_misses=113 result=ok
prof-hart hart=7 samples=4 cycles=550175841 instret=322260436 branch_misses=147 backend_stalls=266106133 icache_misses=177 dcache_misses=294 result=ok
```

从这组数据可以观察到：

- `hart7` 明显更忙
- `backend_stalls` 在前台 hart 上非常突出
- 其余 hart 更接近低强度空转或采样态

这一现象与当前 shell 作为前台交互任务的运行结构相一致。

此外，`prof trace` 已经能输出 per-hart 时间线：

```text
prof-trace hart=7 cycle=406720193908 reason=timer prev_task=0 next_task=0 prev_pid=1 next_pid=1 next_pc=0x11000608
prof-trace hart=7 cycle=407509416851 reason=timer prev_task=0 next_task=0 prev_pid=1 next_pid=1 next_pc=0x1100074c
```

但同时，`prof-sample` 仍显示：

```text
prof-sample hart=0 samples=2 pc=0x1100709c symbol=unknown program=unknown pid=-1 sympc=0x0 symsz=0
```

因此，当前 profiler 的定位为：

- 已有 PMU 风格汇总与 trace 能力
- 尚未完成可靠的函数级热点归因

## 工程评价与局限

### 系统完成度

当前项目的主要成果不在于单一功能点，而在于以下关键链路已经建立：

- **板级启动链**：可构建 SD 卡镜像并直接上板
- **系统交互链**：启动即进入 shell，并可长期交互
- **程序运行链**：程序先成为文件，再装载到内存并执行
- **进程生命周期链**：可创建、等待、终止、回收
- **I/O 链**：控制台与 `memfs` 共用统一 `fd` ABI
- **HPC 链**：可运行 scalar/RVV/parallel-RVV 基准并输出合约行
- **调度分析链**：可切换策略并稳定比较
- **profiling 链**：可输出 PMU 风格计数与 trace

这些链路共同构成了当前系统原型的主体能力。

### 工程特点

第一，系统分层已经基本成型，当前可以清楚识别以下子系统边界：

- boot 与板级初始化
- scheduler
- proc/fd
- memfs
- user program image
- shell
- hpc runtime
- profiler

第二，板级验证覆盖了启动、shell、程序运行、HPC 和 profiler 等关键路径，实验结论建立在实板结果之上。

第三，HPC 部分已经与调度、统计和 profiling 形成统一系统模型，而不是独立的算子演示。

第四，程序文件化与镜像装载使用户程序从静态入口模式演化为可装载执行对象。

第五，项目在“如何真正上板”这件事上投入了相当多的工程工作，而不是把上板视作已有系统的附带结果。这些工作包括启动链路线收敛、板级参数实测确认、K1 串口安全初始化、U-Boot/OpenSBI 专用产物构建、默认启动流改写、SD 镜像与 GPT 分区拼装等。也正因为这些工作完成，当前系统才具备“直接写卡、上电、进入 shell 并继续完成 benchmark/profiler 验证”的板级完整性。

### 主要局限

第一，尚未实现 ELF、MMU 和地址空间隔离，因此系统仍定位为实验型原型，而非通用操作系统。

第二，`parallel-rvv` 性能尚未收敛。当前实现证明并行 runtime 可运行，但不能说明其已经高效。

第三，profiler 尚未完成可靠的符号归因，当前结果主要支持全局趋势分析，而非函数级诊断。

第四，shell 仍为 Unix-lite 实现，不覆盖完整 shell 功能集合。

## 结论

从系统形态和验证范围看，当前版本已经完成既定主线目标，而且这些目标不是停留在 QEMU 环境中的功能演示，而是已经通过 K1 实板启动、运行和测量闭环完成验证：

- 默认 shell 已成立
- 进程系统已成立
- memfs 已成立
- 程序装载执行已成立
- RVV 上下文已成立
- 向量感知调度已成立
- profiler 已成立
- K1 实板链路已成立

可以将其概括为：这是一个围绕 RISC-V RV64/RVV、教学内核演化、程序运行时与系统级性能分析构造的操作系统原型。

未来如果继续推进，最值得做的方向仍然是：

- 引入 ELF 装载
- 优化 parallel-rvv runtime
- 提升 profiler 的符号级归因能力
- 继续清理 runtime 分层

这些工作属于后续深化方向，而不影响当前系统原型的完整性判断。

## 团队分工与个人贡献

以下内容依据 `task` 仓库当前 `HEAD` 的 git 历史整理，并结合代码实现与提交主题归纳各成员在本项目中的主要工作。由于仓库历史中 `KaranocaVe` 与 `karanocave` 使用同一邮箱，以下按同一作者合并统计。为控制篇幅，下表仅列与本项目最终形态直接相关的代表性提交。

### 周士俊（karanocave / KaranocaVe）

**提交邮箱**：16198271+karanocave@user.noreply.gitee.com

#### 任务分工

| 任务模块 | 任务描述 |
| :--- | :--- |
| 项目统筹 | 负责项目总体技术路线的规划、关键模块的阶段整合以及最终结果验收 |
| K1 上板链路 | 负责 K1 板级启动链梳理、专用 U-Boot/OpenSBI 接入、启动环境配置与 SD 镜像交付路径 |
| 用户态总控 | 负责 shell、`user_boot`、用户程序注册以及运行模式切换的总体组织 |
| HPC 集成 | 负责 benchmark 流程组织、样本汇总以及统计输出规范的统一 |

#### 主要提交记录

| 任务模块 | 提交编号 | 完成情况 |
| :--- | :--- | :--- |
| K1 上板链路 | `05862dea` | 完成 MusePi 在 `third_party/u-boot-k1/` 上的 RISC-V 启动路径适配，确立板级 handoff 主线 |
| K1 上板链路 | `a24643b3` | 增补 `env_k1-x-task-sd.txt` 及相关工程引用，形成 MusePiOS 专用 SD 启动环境 |
| K1 上板链路 | `d0d0db6b` | 调整构建目录并补全 K1 镜像目标，统一 `PLATFORM=k1` 的产物组织方式 |
| K1 上板链路 | `71f315cd` | 整理 `docs/K1_BOOT_CHAIN.md` 结论，明确“专用 SD 镜像直接上板”的部署路线 |
| 用户态总控 | `e1c00380` | 建立 shell 交互循环与前台任务管理，形成默认用户入口 |
| 用户态总控 | `799b0661` | 建立用户程序清单并支持按名称装载，完善 `/bin/*` 程序注册机制 |
| HPC 集成 | `c5e3831d` | 在用户侧实现 HPC smoke 与 benchmark 钩子，形成可执行的 benchmark 入口 |
| HPC 集成 | `283b124c` | 统一 benchmark 运行时与统计输出格式，为实验结果整理提供稳定文本基础 |

### 范嘉毅（xrbs）

**提交邮箱**：602718064@qq.com

#### 任务分工

| 任务模块 | 任务描述 |
| :--- | :--- |
| 进程与系统调用 | 负责进程、文件、目录与同步相关系统调用的实现接线及用户接口导出 |
| 调度对比 | 负责 `schedcmp` 运行入口、向量统计接口与调度对比实验路径设计 |
| 多核唤醒机制 | 负责空闲 hart 的阻塞等待、IPI 唤醒与 `wait_u32/wake_u32` 同步机制 |

#### 主要提交记录

| 任务模块 | 提交编号 | 完成情况 |
| :--- | :--- | :--- |
| 进程与系统调用 | `31a1a487` | 增补进程、文件与目录操作接口，扩展 shell 与用户程序可见的系统调用能力 |
| 进程与系统调用 | `c7ac3be5` | 对外提供 `wait_u32` / `wake_u32` 用户态系统调用接口 |
| 调度对比 | `80775dbe` | 接入向量统计策略与查询系统调用，为 `vector-aware` 调度分析提供内核侧支持 |
| 调度对比 | `ff8260a7` | 组织 `schedcmp` 运行入口并收敛旧路径，明确调度对比实验的执行方式 |
| 多核唤醒机制 | `7ec628ca` | 接入 SBI `send_ipi` 扩展调用，建立跨 hart 主动唤醒能力 |
| 多核唤醒机制 | `679f6a2b` | 使空闲 hart 进入 `wfi` 并通过 IPI 唤醒，降低忙等并稳定并行运行时 |

### 杨沁雨（realyangqinyu）

**提交邮箱**：yangqinyu171@outlook.com

#### 任务分工

| 任务模块 | 任务描述 |
| :--- | :--- |
| 进程模型 | 负责进程表、生命周期、孤儿回收、`waitpid/kill` 以及用户映像装载机制 |
| 控制台与前台输入 | 负责前台输入唤醒、行编辑协议与控制台交互细节完善 |
| HPC 运行时与校验 | 负责并行 `for` 运行时、worker 生命周期与自动校验器实现 |

#### 主要提交记录

| 任务模块 | 提交编号 | 完成情况 |
| :--- | :--- | :--- |
| 进程模型 | `2e7193ff` | 建立进程表并实现孤儿回收与 `waitpid` 基础语义 |
| 进程模型 | `0e6af5ee` | 支持用户映像装载并接入完整生命周期管理 |
| 进程模型 | `d84d6fba` | 提供进程元信息查询接口，并补全 `waitpid` / `kill` 语义 |
| 控制台与前台输入 | `0a485a14` | 支持目录遍历、前台映射与输入唤醒，建立 shell 前台/后台交互基础 |
| 控制台与前台输入 | `d4a484eb` | 增加可重绘通道并实现行编辑协议，改善交互式控制台体验 |
| HPC 运行时与校验 | `79663373` | 初始化 worker 配额并建立并行 `for` 调度框架 |
| HPC 运行时与校验 | `1b54a159` | 补全屏障规约与 worker 循环，提升并行运行时稳定性 |
| HPC 运行时与校验 | `7fdaa263` | 校验 RVV benchmark 与调度统计合约，形成自动化验证摘要 |

### 吕书武（Kreap-0）

**提交邮箱**：1493025761@qq.com

#### 任务分工

| 任务模块 | 任务描述 |
| :--- | :--- |
| `memfs` 文件系统 | 负责 inode、路径解析、文件创建、目录遍历、读写偏移与直接写文件能力 |
| RVV 内核支持 | 负责 RVV 编译开关、向量上下文保存恢复以及内核侧向量探针/算子 |
| profiler / PMU | 负责 PMU CSR、调度轨迹采样、按 hart 计数复位与统计摘要导出 |
| K1 镜像工具链 | 负责 K1 SD 镜像工具、GPT/ext4/env 构建以及 OpenSBI/U-Boot 容器化构建链 |

#### 主要提交记录

| 任务模块 | 提交编号 | 完成情况 |
| :--- | :--- | :--- |
| `memfs` 文件系统 | `7e7dfb97` | 建立 inode 表并完成路径解析，为系统级文件抽象奠定基础 |
| `memfs` 文件系统 | `68993f83` | 支持文件创建并提供 `open` / `mkdir` / `unlink` 等核心接口 |
| `memfs` 文件系统 | `80652db1` | 接入 `stat`、读写偏移与目录遍历，完善 `memfs` 的 Unix-lite 语义 |
| RVV 内核支持 | `669e2573` | 引入 RVV 编译开关并预留向量上下文空间 |
| RVV 内核支持 | `9398e63a` | 在 trap 向量中保存与恢复 RVV 上下文，建立向量任务切换链路 |
| profiler / PMU | `aa78d8ec` | 增加 PMU CSR 定义并接入 profiler 初始化钩子 |
| profiler / PMU | `3915b1df` | 读取 PMU 快照并支持每 hart 复位，形成 `prof-hart` 数据来源 |
| K1 镜像工具链 | `6ec87ff8` | 接入 OpenSBI 与 U-Boot 容器化构建链，建立板级 bootloader 产物生成入口 |
| K1 镜像工具链 | `9d9333e1` | 完成 ext4 暂存写入与 GPT 分区生成，形成 K1 SD 镜像拼装流程 |
| K1 镜像工具链 | `0ec602ed` | 接入命令行镜像构建流程并输出 manifest，形成可复现的板级交付物 |

### 冉泽宇（wugengzhongshengqi）

**提交邮箱**：3338929584@qq.com

#### 任务分工

| 任务模块 | 任务描述 |
| :--- | :--- |
| 多核启动与中断调度 | 负责多 hart 启动、控制台一次性初始化以及定时器/软件中断调度路径 |
| 用户程序入口 | 负责前台命令任务、示例程序接入以及 `bench` 入口建立 |
| HPC 服务 | 负责 `hpc_service` 的 benchmark 编排、算子接线和 worker 集启动流程 |

#### 主要提交记录

| 任务模块 | 提交编号 | 完成情况 |
| :--- | :--- | :--- |
| 多核启动与中断调度 | `32d167c0` | 为多 hart 启动建立独立栈并拉起全部 hart |
| 多核启动与中断调度 | `3232974b` | 在内核中启动三个 hart，并保证控制台只初始化一次 |
| 多核启动与中断调度 | `012004eb` | 在软件中断与定时器中断就绪后接入调度调用 |
| 用户程序入口 | `4df9891c` | 新增前台命令任务，建立 `read/scanf` 驱动的交互式用户入口 |
| 用户程序入口 | `5bfac2a8` | 建立 `bench` 入口并完成回环校验，完善用户态 benchmark 调用链 |
| HPC 服务 | `14f23d61` | 初始化 benchmark 作业并接入 `vecadd` 基准路径 |
| HPC 服务 | `30a37ef6` | 接入 `dot` / `matvec` 并统一 benchmark 运行入口 |
| HPC 服务 | `e54da0d6` | 编排单次 benchmark 运行与 worker 集启动，形成最终 `hpc_service` 主流程 |

## 附录

### A. 最新实板验证命令

```text
pwd
mkdir /qa-final
cd /qa-final
touch a
write a hello-final
cat a
write b world-final
cat /qa-final/b
run /bin/writefile /demo-final abc-final
run /bin/cat /demo-final
run echo hello-shell
run /bin/spin 10000000
kill 5
wait 5
policy vector-aware
stats reset
run /bin/bench
run /bin/hpc
run /bin/schedcmp
prof reset
prof show
prof trace
```

### B. 关键证据文件

- 系统级板级串口日志：
  `report-logs/serial-2026-05-28-170214.log`
- HPC 实板 benchmark 日志：
  `report-logs/serial-2026-05-28-225518.log`
