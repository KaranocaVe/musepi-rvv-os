#ifndef __PLATFORM_H__
#define __PLATFORM_H__

/*
 * QEMU RISC-V virt 机器使用 16550a UART，
 * 同时提供若干 VirtIO MMIO 设备。
 */

/*
 * 最大 hart 数量。
 * 参考 QEMU: include/hw/riscv/virt.h
 */
#define MAXNUM_CPU 8

/* 供 os.ld 使用的物理内存大小。 */
#define LENGTH_RAM (128 * 1024 * 1024)

/*
 * QEMU virt 的部分内存映射：
 * 0x00001000 -- 启动 ROM
 * 0x02000000 -- CLINT
 * 0x0C000000 -- PLIC
 * 0x10000000 -- UART0
 * 0x10001000 -- VirtIO 磁盘
 * 0x80000000 -- 启动 ROM 跳转到这里执行内核
 */

/* 这台机器把 UART 寄存器映射到这个物理地址。 */
#define UART0 0x10000000L

/* QEMU virt 中 UART0 对应的 PLIC 中断源编号。 */
#define UART0_IRQ 10

/*
 * 平台级中断控制器（PLIC）寄存器布局。
 * 这里只保留 machine mode 下 UART 输入所需的寄存器。
 */
#define PLIC_BASE 0x0c000000L
#define PLIC_PRIORITY(id) (PLIC_BASE + (id) * 4)
#define PLIC_PENDING(id) (PLIC_BASE + 0x1000 + ((id) / 32) * 4)
#define PLIC_MENABLE(hart, id) \
  (PLIC_BASE + 0x2000 + (hart) * 0x80 + ((id) / 32) * 4)
#define PLIC_MTHRESHOLD(hart) (PLIC_BASE + 0x200000 + (hart) * 0x1000)
#define PLIC_MCLAIM(hart) (PLIC_BASE + 0x200004 + (hart) * 0x1000)
#define PLIC_MCOMPLETE(hart) (PLIC_BASE + 0x200004 + (hart) * 0x1000)

/*
 * CLINT 为每个 hart 提供本地软件中断和定时器中断寄存器。
 * 第 6 次实验只使用 machine timer interrupt 所需的 mtime / mtimecmp。
 */
#define CLINT_BASE 0x02000000L
#define CLINT_MSIP(hartid) (CLINT_BASE + 4 * (hartid))
#define CLINT_MTIMECMP(hartid) (CLINT_BASE + 0x4000 + 8 * (hartid))
#define CLINT_MTIME (CLINT_BASE + 0xBFF8)

/*
 * QEMU virt 复用 SiFive CLINT 配置，mtime 以 10MHz 递增。
 * 这个 timebase 是定时器“校准”的基础值。
 */
#define CLINT_TIMEBASE_FREQ 10000000U

#endif /* __PLATFORM_H__ */
