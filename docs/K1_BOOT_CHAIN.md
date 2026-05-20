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

### 3.4 UART / Console

控制台观察：

- `stdout-path = serial0:115200n8`
- Linux cmdline contains `console=ttyS0,115200n8`
- active runtime console: `ttyS0`

相关 UART 节点：

1. `serial@d4017000`
   - compatible: `spacemit,pxa-uart`
   - status: `okay`
   - base: `0xd4017000`
   - size: `0x10000`
   - IRQ: `42`
   - `reg-shift = 2`
   - `reg-io-width = 4`

2. `uart@d4017100`
   - compatible: `spacemit,pxa-uart`
   - status: `okay`
   - base: `0xd4017100`
   - size: `0x10000`
   - IRQ: `44`

3. `uart@f0612000`
   - compatible: `spacemit,pxa-uart`
   - status: `disabled`
   - base: `0xf0612000`
   - size: `0x10000`
   - IRQ: `43`

4. `r_uart0@c0881000`
   - compatible: `spacemit,rcpu-pxa-uart0`
   - status: `okay`
   - base: `0xc0881000`
   - size: `0x10000`
   - `reg-shift = 2`
   - `reg-io-width = 4`

当前 `task` 真正使用的串口参数：

- `UART0 = 0xd4017000`
- `UART0_IRQ = 42`
- `UART_REG_SHIFT = 2`
- `UART_REG_IO_WIDTH = 4`

### 3.5 中断与时钟

PLIC:

- node: `interrupt-controller@e0000000`
- compatible: `riscv,plic`
- base: `0xe0000000`
- size: `0x04000000`
- `riscv,ndev = 159`
- Linux dmesg: `mapped 159 interrupts with 8 handlers for 16 contexts`

CLINT:

- node: `clint@e4000000`
- compatible: `riscv,clint`
- base: `0xe4000000`
- size: `0x00010000`

Timebase:

- `/proc/device-tree/cpus/timebase-frequency = 24000000`

运行时定时器观察：

- Linux dmesg: `riscv-timer: Timer interrupt in S-mode is available via sstc extension`

当前 `task` 使用的中断与时钟参数：

- `PLIC_BASE = 0xe0000000`
- `CLINT_BASE = 0xe4000000`
- `CLINT_TIMEBASE_FREQ = 24000000`

这些都与当前 `platform.h` 一致，不需要再单独修正；但也再次说明当前正常运行环
境是 SBI/S-mode，不应回退到 machine-timer / machine-CSR 假设。

## 4. 构建入口

统一使用：

```sh
make PLATFORM=k1 TOOLCHAIN=llvm
```

当前 `Makefile` 在 `PLATFORM=k1` 下会默认走 SD 镜像打包链，因此无须再显式
写出 `package-k1-task-sd`。

如需显式写出目标，以下命令仍然等价：

```sh
make PLATFORM=k1 TOOLCHAIN=llvm package-k1-task-sd
```

如需单独重建 bootloader：

```sh
make PLATFORM=k1 TOOLCHAIN=llvm uboot-k1
```

别名：

```sh
make PLATFORM=k1 TOOLCHAIN=llvm package-k1-sd-image
```

入口定义在：

- `Makefile`
- `tools/build_k1_task_sd_image.py`
- `boot/env_k1-x-task-sd.txt`
- `third_party/u-boot-k1/`

## 5. 产物

默认输出目录：

- `out/k1/task-sd-image/task-k1-sd.img`
- `out/k1/task-sd-image/task-k1-bootfs.ext4`
- `out/k1/task-sd-image/task-k1-rootfs.ext4`
- `out/k1/task-sd-image/task-k1-u-boot-env.bin`
- `out/k1/task-sd-image/task-k1-sd-manifest.json`

其中：

- `task-k1-sd.img` 是最终可直接写卡的 raw 镜像
- `task-k1-u-boot-env.bin` 是任务专用 env 分区内容
- `bootfs-tree/` 与 `rootfs-tree/` 是 ext4 重建前的目录树

## 6. 镜像内容

当前默认镜像大小：`512 MiB`

布局如下：

- `0x00000000`：`bootinfo_sd.bin` 与 protective MBR 共存
- `0x00020000`：`FSBL.bin`
- `0x00060000`：任务专用 `u-boot-env.bin`
- `0x00070000`：`fw_dynamic.itb`
- `0x000d0000`：`u-boot.itb`
- `0x00400000`：`bootfs` ext4，label=`boot`
- `0x10400000`：`rootfs` ext4，label=`root`

其中：

- `bootfs` 内含 `env_k1-x.txt`
- `bootfs` 内含 `musepi/os.elf` 与 `musepi/os.bin`
- `bootfs` 内含 `spacemit/musepi/k1-x_MUSE-Pi-Pro.dtb`
- `rootfs` 当前只是保留 GPT 与 label 的占位分区，不参与 MusePiOS 启动

## 7. 专用 env 的行为

专用环境文件为：

- `boot/env_k1-x-task-sd.txt`

它会把以下默认入口全部切到 MusePiOS：

- `autoboot=run musepi_boot`
- `mmc_boot=run musepi_boot`
- `bootcmd=run musepi_boot`

这张镜像不是“先起 Linux，再手动切到内核”，而是上电后直接沿 U-Boot 默认路
径进入 `musepi_boot`。

## 8. 当前 bootfs / 启动链认知

实板 Linux 中观察到的 `/boot/env_k1-x.txt` 很小，只包含：

```text
knl_name=vmlinuz-6.6.63
ramdisk_name=initrd.img-6.6.63
dtb_dir=spacemit/6.6.63
```

这说明两点：

- 板上量产系统里的 `env_k1-x.txt` 更像参数文件，不是完整可见的 U-Boot 脚本
- 真正要稳定切换默认启动流，不能只靠“改一个 Linux bootfs 文本文件”

同时，实板 `/boot` 中观察到的 payload 包括：

- `/boot/vmlinuz-6.6.63`
- `/boot/initrd.img-6.6.63`
- `/boot/spacemit/6.6.63/k1-x_MUSE-Pi-Pro.dtb`
- `/boot/spacemit/6.6.63/` 下的其他 board DTB

Rootfs 观察：

- Linux root mount: `/dev/mmcblk0p6`

也正因为如此，当前仓库已经收敛为“直接重建专用 SD 镜像 + 原始 env 分区”的方
案，而不是继续保留 overlay 路径。

## 9. 当前验证状态

已完成的本地验证：

- `make PLATFORM=k1 TOOLCHAIN=llvm` 通过
- `make PLATFORM=qemu-virt-rv64 TOOLCHAIN=llvm run` 通过
- `make PLATFORM=k1 TOOLCHAIN=llvm package-k1-task-sd` 通过
- 生成的 `.img` 可被 macOS 识别为 GPT 磁盘镜像
- 镜像内 `env` CRC 正确
- 镜像内 `bootcmd` / `autoboot` / `mmc_boot` 均已切到 `run musepi_boot`
- `bootfs` / `rootfs` ext4 superblock 正常
- `bootinfo_sd.bin` 前缀与 protective MBR 已共存写入第 0 扇区

## 10. 写卡方式

生成镜像后，直接写入 SD 卡：

```sh
diskutil list
diskutil unmountDisk /dev/diskN
sudo dd if=out/k1/task-sd-image/task-k1-sd.img of=/dev/rdiskN bs=4m
sync
```

## 11. 还缺什么

当前还没在这台机器上完成的是：**真实 MusePiPro 板级首启**。

Linux 侧探测仍然无法替代的只有少数几个问题：

- 实际早期 U-Boot 里的 `bootcmd`
- 早期 U-Boot 视角下的 `mmc` 编号
- 该 U-Boot 构建里 `bootelf` 是否按预期可用
- 早期 bootloader 当前使用的 staging address
- chainload 到 `task` 时实际交给 payload 的仍是 S-mode 还是别的模式

这些现在都不应该再通过维护第二份 note 来跟踪，而应该直接通过下一轮实板首启
日志来确认。
