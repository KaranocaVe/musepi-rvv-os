#include "platform.h"

	# 每个 hart 分配 1024 字节栈空间
	.equ	STACK_SIZE, 1024

	.global	_start

	.text
_start:
	csrr	t0, mhartid
	mv	tp, t0

	# 所有 hart 都先拿到各自栈顶；hart0 继续启动内核，
	# 其他 hart 等待主核显式放行后进入次核入口。
	slli	t1, t0, 10
	la	sp, stacks + STACK_SIZE
	add	sp, sp, t1
	bnez	t0, secondary_wait

	# 把 .bss 段清零，确保全局/静态未初始化变量符合 C 语义
	la	a0, _bss_start
	la	a1, _bss_end
	bgeu	a0, a1, 2f
1:
	sw	zero, (a0)
	addi	a0, a0, 4
	bltu	a0, a1, 1b
2:
	# 第 7 次实验起，schedule() / switch_to() 会通过 mret 进入任务。
	# 第 9 次实验起，用户任务通过 mret 进入 U-mode；PMP 放开
	# 32-bit 物理地址空间，便于教学内核在同地址空间里访问用户缓冲区。
	li	t0, 0xffffffff
	csrw	pmpaddr0, t0
	li	t0, 0xf
	csrw	pmpcfg0, t0
	li	t0, 3 << 11
	csrc	mstatus, t0
	li	t0, 1 << 7
	csrs	mstatus, t0

	j	start_kernel

secondary_wait:
	li	t1, CLINT_BASE
	slli	t2, tp, 2
	add	t1, t1, t2
1:
	lw	t3, 0(t1)
	beqz	t3, 1b
	sw	zero, 0(t1)
	li	t0, 0xffffffff
	csrw	pmpaddr0, t0
	li	t0, 0xf
	csrw	pmpcfg0, t0
	li	t0, 3 << 11
	csrc	mstatus, t0
	li	t0, 1 << 7
	csrs	mstatus, t0
	j	secondary_hart_main

	# RISC-V ABI 要求 sp 始终保持 16 字节对齐
.balign 16
stacks:
	.skip	STACK_SIZE * MAXNUM_CPU

	.end
