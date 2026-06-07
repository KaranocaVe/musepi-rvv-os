/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Final RISC-V handoff trampoline for task-specific S-mode payloads.
 *
 * After SATP is cleared we must not continue executing arbitrary C code,
 * because the current U-Boot execution context may rely on the existing
 * translation state. This helper performs the last non-returning jump.
 */

#include <linux/linkage.h>

ENTRY(riscv_cleanup_and_jump)
	mv	s0, a0
	mv	s1, a1
	mv	s2, a2
	call	cleanup_before_linux
	mv	a0, s0
	mv	a1, s1
	mv	a2, s2
	j	riscv_jump_to_image
END(riscv_cleanup_and_jump)

ENTRY(riscv_jump_to_image)
	mv	t0, a0
	mv	a0, a1
	mv	a1, a2
	mv	t1, a0
	mv	t2, a1
	fence.i
	mv	a0, t1
	mv	a1, t2
	jr	t0
END(riscv_jump_to_image)
