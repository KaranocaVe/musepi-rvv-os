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
 * 0x00001000 -- boot ROM
 * 0x02000000 -- CLINT
 * 0x0C000000 -- PLIC
 * 0x10000000 -- UART0
 * 0x10001000 -- virtio disk
 * 0x80000000 -- boot ROM 跳转到这里执行内核
 */

/* This machine puts UART registers here in physical memory. */
#define UART0 0x10000000L

#endif /* __PLATFORM_H__ */
