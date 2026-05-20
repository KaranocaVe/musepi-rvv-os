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

unsigned long riscv_boot_image(ulong addr, ulong size, void *fdt)
{
	const void *header = (const void *)fdt;
	u32 dtb_size = fdt ? fdt_totalsize(header) : 0;
	ulong image_size = size ? ALIGN(size, ARCH_DMA_MINALIGN)
				: ARCH_DMA_MINALIGN;

	wdt_stop_all();
	flush_cache(addr, image_size);
	if (dtb_size != 0)
		flush_cache((ulong)fdt, ALIGN(dtb_size, ARCH_DMA_MINALIGN));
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
