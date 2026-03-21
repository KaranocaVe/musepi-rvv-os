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

#endif /* __PLATFORM_H__ */
