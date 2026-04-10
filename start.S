#include "platform.h"

	# 每个 hart 分配 1024 字节栈空间
	.equ	STACK_SIZE, 1024

	.global	_start

	.text
_start:
	# 除 hart 0 外，其余 hart 先停在 park 循环里
	csrr	t0, mhartid
	mv	tp, t0
	bnez	t0, park

	# 把 .bss 段清零，确保全局/静态未初始化变量符合 C 语义
	la	a0, _bss_start
	la	a1, _bss_end
	bgeu	a0, a1, 2f
1:
	sw	zero, (a0)
	addi	a0, a0, 4
	bltu	a0, a1, 1b
2:
	# 栈从高地址向低地址增长，因此把 sp 放到各自栈顶
	slli	t0, t0, 10
	la	sp, stacks + STACK_SIZE
	add	sp, sp, t0

	# 第 7 次实验起，schedule() / switch_to() 会通过 mret 进入任务。
	# 这里预先把返回模式固定为 machine mode，并把 MPIE 置 1，
	# 这样首次 mret 后任务上下文即可带着中断开启状态运行。
	li	t0, 3 << 11 | 1 << 7
	csrs	mstatus, t0

	j	start_kernel

park:
	wfi
	j	park

	# RISC-V ABI 要求 sp 始终保持 16 字节对齐
.balign 16
stacks:
	.skip	STACK_SIZE * MAXNUM_CPU

	.end
