# MusePiPro K1 启动链、板级参数与 SD 镜像

本文档现在是 `task/docs/` 下保留的 K1 板级说明，合并了原先分散在
启动链文档和板级探测文档中的有效信息，只保留当前实际采用的路径：
**直接构建专用 SD 卡镜像并从 SD 启动 MusePiOS**。

其中板级探测信息来自 2026-05-17 的实板只读探测；原始临时输出当时保存在开发
机的 `/tmp/musepi_board_probe/` 下。

## 1. 当前结论

当前 `task` 的 K1 路线已经收敛，不再保留“在现有 Linux bootfs 上追加
overlay”方案，后续统一采用：

- 构建 `out/k1/os.elf` / `out/k1/os.bin`
- 在仓库内 vendoring 的 `third_party/u-boot-k1/` 上直接构建 task 专用 K1 U-Boot
- 生成专用 U-Boot env
- 重建 `bootfs` / `rootfs` ext4
- 拼装 bootloader raw 区、GPT 和分区镜像
- 产出一张可直接写入 SD 卡的 `task-k1-sd.img`

写卡后，目标启动链为：

```text
BootROM -> FSBL -> OpenSBI -> U-Boot -> musepi_boot -> bootmusepi -> os.bin
```

这也是当前仓库唯一保留的板级部署主线：

- 构建专用 SD 镜像
- 写卡
- 上板首启验证

## 2. 当前代码状态

当前 `task` 已经是 **S-mode + SBI** 版本：

- trap / switch 已切到 `sstatus`、`sepc`、`sscratch`、`sret`
- 次级 hart 通过 `sbi_hart_start()` 拉起
- 定时器通过 SBI TIME 扩展设置
- `PLATFORM=qemu-virt-rv64` 本地 smoke test 已通过
- `PLATFORM=k1` 可稳定产出 `out/k1/os.elf` / `out/k1/os.bin`
- `make PLATFORM=k1 TOOLCHAIN=llvm uboot-k1` 可在 `out/k1/uboot/` 产出 task 专用
  `FSBL.bin`、`u-boot-env-default.bin`、`u-boot.itb`、`bootinfo_sd.bin`

K1 侧默认使用 `os.bin`：

- entry 地址：`0x11000000`
- `musepi_boot` 通过 `ext4load ... os.bin` + `ext4load ... dtb` +
  `bootmusepi ${kernel_addr_r} ${dtb_addr}` 直启
- `musepi_bootelf` 仍保留为手工调试入口，使用 `bootelf -p` 加载 `os.elf`；
  task 专用 U-Boot 已把该入口也接到相同的 RISC-V handoff 语义
- 当前 task 构建把内核链接到与 `kernel_addr_r` 对齐的 staging 地址
  `0x11000000`，优先服务 `os.bin` 首启路径

## 3. 板级参数

以下参数来自 2026-05-17 的实板只读探测。这里不再只保留结论，也保留对后续板
级 bring-up 仍有价值的原始事实。

### 3.1 板卡与运行时

- Board model: `spacemit k1-x MUSE-Pi-Pro board`
- DT compatible: `spacemit,k1-x`
- Linux: `Bianbu 3.0.1`, kernel `6.6.63`
- U-Boot version: `2022.10spacemit-dirty`
- SBI spec: `SBI specification v1.0`
- SBI implementation ID: `0x1`
- SBI extensions directly observed: `RFENCE`, `IPI`

含义很明确：

- 板上量产链路本身就是 `OpenSBI -> U-Boot -> Linux`
- `task` 必须按 S-mode + SBI 链路接入，不能再假设直接接管 M-mode

### 3.2 CPU / Hart

- `riscv64`
- little-endian
- boot hart: `0`
- online CPUs: `8`
- CPU model: `Spacemit X60`
- ISA from DT: `rv64imafdcv`
- MMU: `sv39`
- CPU max frequency: `1600 MHz`
- CPU min frequency: `614.4 MHz`
- cpufreq driver: `cpufreq-dt`
- cpufreq governor: `performance`
- cpufreq policy scope: CPUs `0-7`
- `marchid = 0x8000000058000001`
- `mimpid = 0x1000000049772200`
- `mvendorid = 0x710`

`/proc/cpuinfo` 中额外可见的 ISA 细节：

- base: `rv64imafdcv_zicbom_zicboz_zicntr_zicond_zicsr_zifencei_zihintpause_zihpm`
- fp / half / compressed / bitmanip: `zfh zfhmin zca zcd zba zbb zbc zbs`
- vector-related: `zve32f zve32x zve64d zve64f zve64x zvfh zvfhmin zvkt`
- supervisor / timer-related: `sstc svinval svnapot svpbmt`

Linux sysfs 与 `lscpu` 中可见的 cache 信息：

- per-core L1I: `32 KiB`
- per-core L1D: `32 KiB`
- L2: `512 KiB` shared by CPUs `0-3`
- aggregate L1I: `256 KiB`
- aggregate L1D: `256 KiB`
- aggregate L2: `1 MiB`

这与当前平台定义一致：

- `MAXNUM_CPU 8`
- `PLATFORM_ACTIVE_HARTS 8`

同时也说明：

- RVV 在硬件上是存在的
- `sstc` 在运行时可见，符合当前 S-mode timer 方向

### 3.3 内存

设备树暴露两段 DRAM：

- `memory@0`: base `0x00000000`, size `0x80000000` (2 GiB)
- `memory@100000000`: base `0x100000000`, size `0x180000000` (6 GiB)

`/proc/iomem` 摘要：

- `0x00000000 - 0x0007ffff`: reserved
- `0x00080000 - 0x000fffff`: system RAM
- `0x00100000 - 0x005fffff`: reserved
- `0x00600000 - 0x2ff3ffff`: system RAM
- `0x2ff40000 - 0x2fffffff`: reserved
- `0x30000000 - 0x7fffffff`: system RAM
- `0x100000000 - 0x27fffffff`: system RAM

保留区观察：

- `mmode_resv0@0`: `0x00000000 - 0x0007ffff`
- CMA pool: `0x58000000 - 0x6fffffff` (384 MiB)
- low-memory remoteproc / vring / buffer reservations:
  `0x00100000 - 0x006fffff`
- `dpu_reserved@2ff40000`: near `0x30000000`

chosen 节点下观察到的 initrd：

- initrd start: `0x7ca7e000`
- initrd end: `0x7dd7d031`

当前 `task` 选用：

- `PLATFORM_RAM_BASE 0x11000000`
- `PLATFORM_RAM_LENGTH 128 MiB`

这仍然是合理选择，因为它位于低地址 system RAM 内，且远离 `0x00100000 -
0x006fffff` 的保留区，也低于 `0x2ff40000` 附近的显示保留区；更重要的是，它与
U-Boot 当前实际使用的 `kernel_addr_r` 对齐，`bootelf` 可以原地解析并落段。

