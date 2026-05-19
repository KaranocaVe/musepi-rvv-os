// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2017 Andes Technology Corporation
 * Rick Chen, Andes Technology Corporation <rick@andestech.com>
 */

#include <common.h>
#include <command.h>
#include <hang.h>
#include <cpu_func.h>
#include <wdt.h>
#include <asm/global_data.h>
#include <asm/cache.h>
#include <asm/csr.h>
#include <asm/u-boot-riscv.h>

DECLARE_GLOBAL_DATA_PTR;

void riscv_debug_uart_putc(char ch)
{
#ifdef CONFIG_TARGET_SPACEMIT_K1X
	volatile u32 * const base = (volatile u32 *)0xd4017000;

	while ((base[5] & 0x20) == 0)
		;
	base[0] = (u32)(unsigned char)ch;
#else
	serial_putc(ch);
#endif
}

void riscv_debug_uart_puts(const char *s)
{
	while (*s)
		riscv_debug_uart_putc(*s++);
}

static void riscv_debug_uart_puthex_nibble(u8 value)
{
	value &= 0xf;
	riscv_debug_uart_putc(value < 10 ? '0' + value : 'a' + (value - 10));
}

void riscv_debug_uart_puthex(ulong value)
{
	int shift;

	for (shift = (int)(sizeof(value) * 8) - 4; shift >= 0; shift -= 4)
		riscv_debug_uart_puthex_nibble((u8)(value >> shift));
}

void riscv_debug_dump_words(const char *label, ulong addr, int words)
{
	const u32 *p = (const u32 *)addr;
	int i;

	printf("## %s @ 0x%08lx:", label, addr);
	for (i = 0; i < words; i++)
		printf(" %08x", p[i]);
	printf("\n");
}

void riscv_debug_print_handoff_state(const char *stage, ulong addr, void *fdt)
{
	riscv_debug_uart_puts("\n[task:");
	riscv_debug_uart_puts(stage);
	riscv_debug_uart_puts("] entry=");
	riscv_debug_uart_puthex(addr);
	riscv_debug_uart_puts(" fdt=");
	riscv_debug_uart_puthex((ulong)fdt);
	riscv_debug_uart_puts(" hart=");
	riscv_debug_uart_puthex((ulong)gd->arch.boot_hart);
	riscv_debug_uart_puts(" satp=");
	riscv_debug_uart_puthex(csr_read(CSR_SATP));
	riscv_debug_uart_puts(" sp=");
	riscv_debug_uart_puthex((ulong)__builtin_frame_address(0));
	riscv_debug_uart_puts(" ra=");
	riscv_debug_uart_puthex((ulong)__builtin_return_address(0));
	riscv_debug_uart_puts(" reloc=");
	riscv_debug_uart_puthex(gd->relocaddr);
	riscv_debug_uart_puts(" ram_base=");
	riscv_debug_uart_puthex(gd->ram_base);
	riscv_debug_uart_puts(" ram_top=");
	riscv_debug_uart_puthex((ulong)gd->ram_top);
	riscv_debug_uart_puts("\n");
}

unsigned long riscv_boot_image(ulong addr, ulong size, void *fdt)
{
	const void *header = (const void *)fdt;
	u32 dtb_size = fdt ? fdt_totalsize(header) : 0;
	ulong image_size = size ? ALIGN(size, ARCH_DMA_MINALIGN)
				: ARCH_DMA_MINALIGN;
	int ret;

	riscv_debug_uart_puts("\n[task:handoff] entry=");
	riscv_debug_uart_puthex(addr);
	riscv_debug_uart_puts(" size=");
	riscv_debug_uart_puthex(size);
	riscv_debug_uart_puts(" image=");
	riscv_debug_uart_puthex(image_size);
	riscv_debug_uart_puts(" hart=");
	riscv_debug_uart_puthex((ulong)gd->arch.boot_hart);
	riscv_debug_uart_puts(" fdt=");
	riscv_debug_uart_puthex((ulong)fdt);
	riscv_debug_uart_puts(" dtb_size=");
	riscv_debug_uart_puthex((ulong)dtb_size);
	riscv_debug_uart_puts(" gd_fdt=");
	riscv_debug_uart_puthex((ulong)gd->arch.firmware_fdt_addr);
	riscv_debug_uart_puts("\n");
	riscv_debug_uart_putc('W');
	ret = wdt_stop_all();
	riscv_debug_uart_putc('w');
	riscv_debug_uart_puthex((ulong)ret);
	riscv_debug_uart_putc('\n');
	riscv_debug_uart_putc('F');
	flush_cache(addr, image_size);
	riscv_debug_uart_putc('f');
	if (dtb_size != 0)
		riscv_debug_uart_putc('D');
	if (dtb_size != 0)
		flush_cache((ulong)fdt, ALIGN(dtb_size, ARCH_DMA_MINALIGN));
	if (dtb_size != 0)
		riscv_debug_uart_putc('d');
	riscv_debug_uart_putc('P');
	riscv_cleanup_and_jump(addr, gd->arch.boot_hart, fdt);
	hang();
}

unsigned long do_go_exec(ulong (*entry)(int, char * const []),
			 int argc, char *const argv[])
{
	(void)argc;
	(void)argv;
	return riscv_boot_image((ulong)entry, ARCH_DMA_MINALIGN,
				(void *)gd->arch.firmware_fdt_addr);
}
