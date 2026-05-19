// SPDX-License-Identifier: GPL-2.0+
/*
 * MusePiOS task-specific boot helpers.
 */

#include <common.h>
#include <command.h>
#include <env.h>
#include <asm/global_data.h>
#include <asm/u-boot-riscv.h>

DECLARE_GLOBAL_DATA_PTR;

static int do_bootmusepi(struct cmd_tbl *cmdtp, int flag, int argc,
			 char *const argv[])
{
	ulong addr;
	ulong size;
	ulong fdt_addr;
	unsigned long ret;

	(void)cmdtp;
	(void)flag;

	if (argc < 3 || argc > 4)
		return CMD_RET_USAGE;

	addr = hextoul(argv[1], NULL);
	size = hextoul(argv[2], NULL);
	if (argc == 4)
		fdt_addr = hextoul(argv[3], NULL);
	else
		fdt_addr = env_get_hex("dtb_addr", gd->arch.firmware_fdt_addr);

	printf("## Starting MusePiOS: entry=0x%08lx size=0x%08lx hart=%lu fdt=0x%08lx\n",
	       addr, size, gd->arch.boot_hart, fdt_addr);
	riscv_debug_print_handoff_state("bootmusepi", addr, (void *)fdt_addr);
	riscv_debug_uart_puts("[task:bootmusepi:size]=");
	riscv_debug_uart_puthex(size);
	riscv_debug_uart_putc('\n');
	ret = riscv_boot_image(addr, size, (void *)fdt_addr);

	printf("## MusePiOS returned unexpectedly, rc=0x%08lx\n", ret);
	return CMD_RET_FAILURE;
}

U_BOOT_CMD(
	bootmusepi, 4, 0, do_bootmusepi,
	"start MusePiOS S-mode image",
	"addr size [fdtaddr]\n"
	"    - start MusePiOS at 'addr', flush 'size' bytes, passing a0=boot_hart and a1=fdtaddr"
);
