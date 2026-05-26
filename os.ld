/*
 * RVOS 教学内核链接脚本
 * 负责把内核各段放到当前平台的 RAM 中。
 */

#include "platform.h"

/* 目标架构为 RISC-V。 */
OUTPUT_ARCH("riscv")

/* 内核入口定义在 start.S 中。 */
ENTRY(_start)

/*
 * RAM_BASE / LENGTH_RAM 由当前平台头文件提供；K1 这类真板平台允许通过
 * 编译选项覆盖默认装载地址。
 */
MEMORY
{
	ram (rwx) : ORIGIN = RAM_BASE, LENGTH = LENGTH_RAM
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
		/*
		 * 显式提供 RISC-V small-data 基准点，避免链接器把
		 * __global_pointer$ 退化到错误的低地址常量。
		 */
		PROVIDE(__global_pointer$ = _data_start + 0x800);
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
