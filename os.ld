/*
 * RVOS 第 2 章链接脚本
 * 负责把内核各段放到 QEMU virt 机器的 RAM 中。
 */

#include "platform.h"

/* 目标架构为 RISC-V。 */
OUTPUT_ARCH("riscv")

/* 内核入口定义在 start.S 中。 */
ENTRY(_start)

/*
 * QEMU virt 默认从 0x80000000 开始执行我们加载的内核。
 * LENGTH_RAM 定义在 platform.h 中。
 */
MEMORY
{
	ram (wxa!ri) : ORIGIN = 0x80000000, LENGTH = LENGTH_RAM
}

/*
 * 这里把输入段映射到最终镜像中，并导出若干边界符号，
 * 供 mem.S / page.c 查询内核布局。
 */
SECTIONS
{
	.text : {
		PROVIDE(_text_start = .);
		*(.text .text.*)
		PROVIDE(_text_end = .);
	} >ram

	.rodata : {
		PROVIDE(_rodata_start = .);
		*(.rodata .rodata.*)
		PROVIDE(_rodata_end = .);
	} >ram

	.data : {
		/*
		 * 仍然把数据段按 4 KiB 对齐，让后续堆布局更规整，
		 * 便于在 GDB 中观察 kmalloc 返回地址。
		 */
		. = ALIGN(4096);
		PROVIDE(_data_start = .);
		*(.sdata .sdata.*)
		*(.data .data.*)
		PROVIDE(_data_end = .);
	} >ram

	.bss : {
		PROVIDE(_bss_start = .);
		*(.sbss .sbss.*)
		*(.bss .bss.*)
		*(COMMON)
		PROVIDE(_bss_end = .);
	} >ram

	PROVIDE(_memory_start = ORIGIN(ram));
	PROVIDE(_memory_end = ORIGIN(ram) + LENGTH(ram));

	PROVIDE(_heap_start = _bss_end);
	PROVIDE(_heap_size = _memory_end - _heap_start);
}
