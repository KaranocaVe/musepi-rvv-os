/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * (C) Copyright 2002
 * Sysgo Real-Time Solutions, GmbH <www.elinos.com>
 * Marius Groeger <mgroeger@sysgo.de>
 *
 * Copyright (C) 2017 Andes Technology Corporation
 * Rick Chen, Andes Technology Corporation <rick@andestech.com>
 */

#ifndef _U_BOOT_RISCV_H_
#define _U_BOOT_RISCV_H_	1

/* cpu/.../cpu.c */
int cleanup_before_linux(void);
unsigned long riscv_boot_image(ulong addr, ulong size, void *fdt);
void __noreturn riscv_cleanup_and_jump(ulong addr, ulong hart, void *fdt);
void __noreturn riscv_jump_to_image(ulong addr, ulong hart, void *fdt);
void riscv_debug_dump_words(const char *label, ulong addr, int words);
void riscv_debug_uart_putc(char ch);
void riscv_debug_uart_puts(const char *s);
void riscv_debug_uart_puthex(ulong value);
void riscv_debug_print_handoff_state(const char *stage, ulong addr, void *fdt);

/* board/.../... */
int board_init(void);
void board_quiesce_devices(void);
int riscv_board_reserved_mem_fixup(void *fdt);
int riscv_fdt_copy_resv_mem_node(const void *src_fdt, void *dest_fdt);

#endif	/* _U_BOOT_RISCV_H_ */
