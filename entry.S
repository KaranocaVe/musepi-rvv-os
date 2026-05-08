#define LOAD		lw
#define STORE		sw
#define SIZE_REG	4
/* 只允许 switch_to() 覆盖返回模式和中断恢复位，保留 mstatus 其他状态。 */
#define MSTATUS_SWITCH_MASK	((3 << 11) | (1 << 7))

/*
 * 保存当前任务的通用寄存器。
 * 上下文结构必须与 os.h 中 struct context 的字段顺序严格一致；
 * pc/mstatus 在 trap_vector 中额外保存。
 */
.macro reg_save base
	STORE ra,   0*SIZE_REG(\base)
	STORE sp,   1*SIZE_REG(\base)
	STORE gp,   2*SIZE_REG(\base)
	STORE tp,   3*SIZE_REG(\base)
	STORE t0,   4*SIZE_REG(\base)
	STORE t1,   5*SIZE_REG(\base)
	STORE t2,   6*SIZE_REG(\base)
	STORE s0,   7*SIZE_REG(\base)
	STORE s1,   8*SIZE_REG(\base)
	STORE a0,   9*SIZE_REG(\base)
	STORE a1,  10*SIZE_REG(\base)
	STORE a2,  11*SIZE_REG(\base)
	STORE a3,  12*SIZE_REG(\base)
	STORE a4,  13*SIZE_REG(\base)
	STORE a5,  14*SIZE_REG(\base)
	STORE a6,  15*SIZE_REG(\base)
	STORE a7,  16*SIZE_REG(\base)
	STORE s2,  17*SIZE_REG(\base)
	STORE s3,  18*SIZE_REG(\base)
	STORE s4,  19*SIZE_REG(\base)
	STORE s5,  20*SIZE_REG(\base)
	STORE s6,  21*SIZE_REG(\base)
	STORE s7,  22*SIZE_REG(\base)
	STORE s8,  23*SIZE_REG(\base)
	STORE s9,  24*SIZE_REG(\base)
	STORE s10, 25*SIZE_REG(\base)
	STORE s11, 26*SIZE_REG(\base)
	STORE t3,  27*SIZE_REG(\base)
	STORE t4,  28*SIZE_REG(\base)
	STORE t5,  29*SIZE_REG(\base)
	/* t6 作为基址寄存器，最后单独保存。 */
.endm

/* 从任务上下文恢复通用寄存器。 */
.macro reg_restore base
	LOAD ra,   0*SIZE_REG(\base)
	LOAD sp,   1*SIZE_REG(\base)
	LOAD gp,   2*SIZE_REG(\base)
	LOAD tp,   3*SIZE_REG(\base)
	LOAD t0,   4*SIZE_REG(\base)
	LOAD t1,   5*SIZE_REG(\base)
	LOAD t2,   6*SIZE_REG(\base)
	LOAD s0,   7*SIZE_REG(\base)
	LOAD s1,   8*SIZE_REG(\base)
	LOAD a0,   9*SIZE_REG(\base)
	LOAD a1,  10*SIZE_REG(\base)
	LOAD a2,  11*SIZE_REG(\base)
	LOAD a3,  12*SIZE_REG(\base)
	LOAD a4,  13*SIZE_REG(\base)
	LOAD a5,  14*SIZE_REG(\base)
	LOAD a6,  15*SIZE_REG(\base)
	LOAD a7,  16*SIZE_REG(\base)
	LOAD s2,  17*SIZE_REG(\base)
	LOAD s3,  18*SIZE_REG(\base)
	LOAD s4,  19*SIZE_REG(\base)
	LOAD s5,  20*SIZE_REG(\base)
	LOAD s6,  21*SIZE_REG(\base)
	LOAD s7,  22*SIZE_REG(\base)
	LOAD s8,  23*SIZE_REG(\base)
	LOAD s9,  24*SIZE_REG(\base)
	LOAD s10, 25*SIZE_REG(\base)
	LOAD s11, 26*SIZE_REG(\base)
	LOAD t3,  27*SIZE_REG(\base)
	LOAD t4,  28*SIZE_REG(\base)
	LOAD t5,  29*SIZE_REG(\base)
	LOAD t6,  30*SIZE_REG(\base)
.endm

.text

/*
 * 所有陷入都进入这里。mscratch 始终保存当前 hart 的 struct context *，
 * t6 通过 csrrw 临时换出作为保存/恢复基址。
 */
.globl trap_vector
.balign 4
trap_vector:
	csrrw	t6, mscratch, t6
	reg_save t6

	mv	t5, t6
	csrr	t6, mscratch
	STORE	t6, 30*SIZE_REG(t5)

	csrr	a0, mepc
	STORE	a0, 31*SIZE_REG(t5)
	csrr	a0, mstatus
	STORE	a0, 32*SIZE_REG(t5)

	csrw	mscratch, t5

	csrr	a0, mepc
	csrr	a1, mcause
	csrr	a2, mscratch
	call	trap_handler

	csrw	mepc, a0

	csrr	t6, mscratch
	reg_restore t6
	mret

/*
 * void switch_to(struct context *next);
 * a0 = next
 *
 * 当前任务现场总是由 trap_vector 保存。
 * switch_to() 只装载“下一个任务”的上下文，并用该上下文中的 pc/mstatus
 * 决定 mret 返回地址、返回模式和中断状态。
 */
.globl switch_to
.balign 4
switch_to:
	csrci	mstatus, 0x8
	csrw	mscratch, a0
	LOAD	t0, 31*SIZE_REG(a0)
	csrw	mepc, t0
	LOAD	t0, 32*SIZE_REG(a0)
	li	t1, MSTATUS_SWITCH_MASK
	csrc	mstatus, t1
	and	t0, t0, t1
	csrs	mstatus, t0
	mv	t6, a0
	reg_restore t6
	mret

	.end
