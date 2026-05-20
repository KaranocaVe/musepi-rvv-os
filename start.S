#include "platform.h"
#include "context_layout.h"

#define REG_BYTES 8

	# 每个 hart 分配 1024 字节栈空间
	.equ	STACK_SIZE, 1024
	# 必须与 sizeof(struct context) 保持一致；C 侧由 _Static_assert 守护。
	.equ	CONTEXT_SIZE, CONTEXT_SIZE_BYTES

	.global	_start
	.extern trap_vector
	.extern g_boot_context
	.extern g_boot_claim
	.extern g_boot_release_flag
	.extern __global_pointer$

	.text
_start:
	# 入口分流：SBI HSM 拉起的次级 hart 入口时 a0=hartid, a1=opaque。
	# 主 hart 由 U-Boot bootelf 进入，a1 不会等于 SECONDARY_HART_OPAQUE。
	li	t1, PLATFORM_SECONDARY_HART_OPAQUE
	beq	a1, t1, .Lsecondary_entry

	# ===== 主 hart 启动路径 =====
	# OpenSBI 把 boot hart id 放在 a0；内核约定 tp 始终缓存当前 hart id。
	mv	tp, a0
	la	gp, __global_pointer$

	la	t2, trap_vector
	csrw	stvec, t2

	la	t2, g_boot_context
	csrw	sscratch, t2

	# boot-hart claim：amoswap.w.aq 把 1 写入 g_boot_claim 并取旧值。
	la	t2, g_boot_claim
	li	t3, 1
	amoswap.w.aq t4, t3, (t2)

	# 清 .bss
	la	a0, _bss_start
	la	a1, _bss_end
	bgeu	a0, a1, .Lbss_done
.Lbss_loop:
	sb	zero, 0(a0)
	addi	a0, a0, 1
	bltu	a0, a1, .Lbss_loop
.Lbss_done:

	# 打开 sstatus.SPIE，让 sret 返回时恢复中断。
	li	t0, 1 << 5
	csrs	sstatus, t0

#ifdef CONFIG_RVV
	# RVV bring-up：把 supervisor VS 置为 Initial。
	li	t0, (1 << 9)
	csrs	sstatus, t0
#endif

	# 主 hart 用 hart 0 槽：sp = stacks + STACK_SIZE
	la	sp, stacks + STACK_SIZE

	li	a0, 0
	jal	ra, start_kernel

	# start_kernel 不应返回。
.Lhang_main:
	wfi
	j	.Lhang_main

	# ===== 次级 hart 启动路径 =====
	# 进入时 a0=hartid, a1=PLATFORM_SECONDARY_HART_OPAQUE。
.Lsecondary_entry:
	mv	tp, a0
	la	gp, __global_pointer$

	# sp = stacks + (hartid + 1) * STACK_SIZE
	la	sp, stacks
	addi	t1, a0, 1
	slli	t1, t1, 10
	add	sp, sp, t1

	la	t1, trap_vector
	csrw	stvec, t1

	# sscratch = &g_boot_context[hartid]
	la	t1, g_boot_context
	li	t2, CONTEXT_SIZE
	mul	t2, a0, t2
	add	t1, t1, t2
	csrw	sscratch, t1

	li	t0, 1 << 5
	csrs	sstatus, t0

#ifdef CONFIG_RVV
	li	t0, (1 << 9)
	csrs	sstatus, t0
#endif

	# secondary_hart_main(opaque)
	mv	a0, a1
	j	secondary_hart_main

	# RISC-V ABI 要求 sp 始终保持 16 字节对齐
.balign 16
stacks:
	.skip	STACK_SIZE * MAXNUM_CPU

	.end
