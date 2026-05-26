#ifndef __PLATFORM_H__
#define __PLATFORM_H__

#ifndef CONFIG_PLATFORM_QEMU_VIRT_RV32
#ifndef CONFIG_PLATFORM_QEMU_VIRT_RV64
#ifndef CONFIG_PLATFORM_K1
#define CONFIG_PLATFORM_QEMU_VIRT_RV64 1
#endif
#endif
#endif

#if defined(CONFIG_PLATFORM_K1) && (__riscv_xlen != 64)
#error "SpacemiT K1 requires an RV64 build"
#endif

#if defined(CONFIG_PLATFORM_QEMU_VIRT_RV32) || defined(CONFIG_PLATFORM_QEMU_VIRT_RV64)

// QEMU RISC-V virt 的内存映射与 SiFive 风格 PLIC/CLINT 兼容。
#ifndef PLATFORM_RAM_BASE
#define PLATFORM_RAM_BASE 0x80200000
#endif

#ifndef PLATFORM_RAM_LENGTH
#define PLATFORM_RAM_LENGTH ((128 * 1024 * 1024) - (PLATFORM_RAM_BASE - 0x80000000))
#endif

#define PLATFORM_NAME "qemu-virt"
#define MAXNUM_CPU 8
#ifndef PLATFORM_ACTIVE_HARTS
#define PLATFORM_ACTIVE_HARTS 3U
#endif
#define RAM_BASE PLATFORM_RAM_BASE
#define LENGTH_RAM PLATFORM_RAM_LENGTH

#define UART0 0x10000000
#define UART0_IRQ 10
#define UART_REG_SHIFT 0
#define UART_REG_IO_WIDTH 1
#define UART_PRESERVE_BOOT_CONFIG 0

#define PLIC_BASE 0x0c000000
#define CLINT_BASE 0x02000000
#define CLINT_TIMEBASE_FREQ 10000000U

#elif defined(CONFIG_PLATFORM_K1)

// SpacemiT K1 / MusePiPro 的最小启动参数来自上游 DTS：
// - uart0: 0xd4017000, reg-shift=2, reg-io-width=4
// - PLIC:  0xe0000000
// - CLINT: 0xe4000000
// - timebase-frequency = 24000000
//
// 裸机镜像的实际装载地址取决于 OpenSBI / U-Boot 启动脚本，因此允许通过
// PLATFORM_RAM_BASE 覆盖。当前默认值选在 K1 实板上经 bootelf 验证更稳定的
// 低地址 staging 区，避免把 PT_LOAD 段落到 4 GiB 以上地址。
#ifndef PLATFORM_RAM_BASE
#define PLATFORM_RAM_BASE 0x11000000
#endif

#ifndef PLATFORM_RAM_LENGTH
#define PLATFORM_RAM_LENGTH (128 * 1024 * 1024)
#endif

#define PLATFORM_NAME "spacemit-k1"
#define MAXNUM_CPU 8
#ifndef PLATFORM_ACTIVE_HARTS
#define PLATFORM_ACTIVE_HARTS 8U
#endif
#define RAM_BASE PLATFORM_RAM_BASE
#define LENGTH_RAM PLATFORM_RAM_LENGTH

#define UART0 0xd4017000
#define UART0_IRQ 42
#define UART_REG_SHIFT 2
#define UART_REG_IO_WIDTH 4
#define UART_PRESERVE_BOOT_CONFIG 1

#define PLIC_BASE 0xe0000000
#define CLINT_BASE 0xe4000000
#define CLINT_TIMEBASE_FREQ 24000000U

#else
#error "unknown platform configuration"
#endif

// 平台级中断控制器（PLIC）寄存器布局。
#define PLIC_PRIORITY(id) (PLIC_BASE + (id) * 4U)
#define PLIC_PENDING(id) (PLIC_BASE + 0x1000 + ((id) / 32U) * 4U)
#define PLIC_ENABLE_STRIDE 0x80U
#define PLIC_CONTEXT_STRIDE 0x1000U
#define PLIC_MENABLE(hart, id)                                                 \
  (PLIC_BASE + 0x2000 + ((hart) * 2U) * PLIC_ENABLE_STRIDE +                  \
   ((id) / 32U) * 4U)
#define PLIC_SENABLE(hart, id)                                                 \
  (PLIC_BASE + 0x2000 + ((hart) * 2U + 1U) * PLIC_ENABLE_STRIDE +             \
   ((id) / 32U) * 4U)
#define PLIC_MTHRESHOLD(hart)                                                  \
  (PLIC_BASE + 0x200000 + ((hart) * 2U) * PLIC_CONTEXT_STRIDE)
#define PLIC_STHRESHOLD(hart)                                                  \
  (PLIC_BASE + 0x200000 + ((hart) * 2U + 1U) * PLIC_CONTEXT_STRIDE)
#define PLIC_MCLAIM(hart)                                                      \
  (PLIC_BASE + 0x200004 + ((hart) * 2U) * PLIC_CONTEXT_STRIDE)
#define PLIC_SCLAIM(hart)                                                      \
  (PLIC_BASE + 0x200004 + ((hart) * 2U + 1U) * PLIC_CONTEXT_STRIDE)
#define PLIC_MCOMPLETE(hart) (PLIC_BASE + 0x200004 + (hart) * 0x1000U)
#define PLIC_SCOMPLETE(hart) PLIC_SCLAIM(hart)

// CLINT 为每个 hart 提供本地软件中断和定时器中断寄存器。
#define CLINT_MSIP(hartid) (CLINT_BASE + 4U * (hartid))
#define CLINT_MTIMECMP(hartid) (CLINT_BASE + 0x4000 + 8U * (hartid))
#define CLINT_MTIME (CLINT_BASE + 0xBFF8)

// 通过 SBI HSM 拉起的次级 hart 会把这个 opaque 作为 a1 传给 _start，
// 用来和 OpenSBI 首次引导的 boot hart 区分开。
#define PLATFORM_SECONDARY_HART_OPAQUE 0x5a5aa55aUL

// 某些 OpenSBI/QEMU 组合会在冷启动时直接把所有 hart 都送到同一个
// S-mode 入口。非主 hart 会先带着这个标记在 _start 里等待主 hart
// 完成一次性初始化，而不是重复执行全局 bring-up。
#define PLATFORM_COLDBOOT_SECONDARY_OPAQUE 0x434f4c44UL

#endif // __PLATFORM_H__
