#include "context_layout.h"

#define LOAD		ld
#define STORE		sd
#define SIZE_REG	8
/* 只允许 switch_to() 覆盖 supervisor 返回模式和中断恢复位。 */
#define SSTATUS_SWITCH_MASK	((1 << 10) | (1 << 9) | (1 << 8) | (1 << 5))

#define RVV_AREA_OFFSET		CONTEXT_RVV_AREA_OFFSET
#define RVV_VL_OFFSET		RVV_CONTEXT_VL_OFFSET
#define RVV_VTYPE_OFFSET	RVV_CONTEXT_VTYPE_OFFSET
#define RVV_VSTART_OFFSET	RVV_CONTEXT_VSTART_OFFSET
#define RVV_VCSR_OFFSET		RVV_CONTEXT_VCSR_OFFSET
#define RVV_VREGS_OFFSET	RVV_CONTEXT_VREGS_OFFSET
#define SSTATUS_VS_MASK		(3 << 9)
#define SSTATUS_VS_DIRTY	(3 << 9)

/*
 * 保存当前任务的通用寄存器。
 * 上下文结构必须与 os.h 中 struct context 的字段顺序严格一致；
 * pc/status 在 trap_vector 中额外保存。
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

#ifdef CONFIG_RVV
.macro rvv_save base
	LOAD	t0, RVV_AREA_OFFSET(\base)
	beqz	t0, 999f
	csrr	t0, vl
	LOAD	t2, RVV_AREA_OFFSET(\base)
	STORE	t0, RVV_VL_OFFSET(t2)
	csrr	t0, vtype
	STORE	t0, RVV_VTYPE_OFFSET(t2)
	csrr	t0, vstart
	STORE	t0, RVV_VSTART_OFFSET(t2)
	csrr	t0, vcsr
	STORE	t0, RVV_VCSR_OFFSET(t2)

	/*
	 * whole-register load/store 同样受 vstart 约束。
	 * 为了完整保存整个 VLEN 状态，保存完原始 vstart 后先清零，再执行 vs1r.v。
	 */
	csrw	vstart, zero
	la	t1, g_rvv_vlenb
	LOAD	t1, 0(t1)
	addi	t0, t2, RVV_VREGS_OFFSET
	vs1r.v	v0, (t0)
	add	t0, t0, t1
	vs1r.v	v1, (t0)
	add	t0, t0, t1
	vs1r.v	v2, (t0)
	add	t0, t0, t1
	vs1r.v	v3, (t0)
	add	t0, t0, t1
	vs1r.v	v4, (t0)
	add	t0, t0, t1
	vs1r.v	v5, (t0)
	add	t0, t0, t1
	vs1r.v	v6, (t0)
	add	t0, t0, t1
	vs1r.v	v7, (t0)
	add	t0, t0, t1
	vs1r.v	v8, (t0)
	add	t0, t0, t1
	vs1r.v	v9, (t0)
	add	t0, t0, t1
	vs1r.v	v10, (t0)
	add	t0, t0, t1
	vs1r.v	v11, (t0)
	add	t0, t0, t1
	vs1r.v	v12, (t0)
	add	t0, t0, t1
	vs1r.v	v13, (t0)
	add	t0, t0, t1
	vs1r.v	v14, (t0)
	add	t0, t0, t1
	vs1r.v	v15, (t0)
	add	t0, t0, t1
	vs1r.v	v16, (t0)
	add	t0, t0, t1
	vs1r.v	v17, (t0)
	add	t0, t0, t1
	vs1r.v	v18, (t0)
	add	t0, t0, t1
	vs1r.v	v19, (t0)
	add	t0, t0, t1
	vs1r.v	v20, (t0)
	add	t0, t0, t1
	vs1r.v	v21, (t0)
	add	t0, t0, t1
	vs1r.v	v22, (t0)
	add	t0, t0, t1
	vs1r.v	v23, (t0)
	add	t0, t0, t1
	vs1r.v	v24, (t0)
	add	t0, t0, t1
	vs1r.v	v25, (t0)
	add	t0, t0, t1
	vs1r.v	v26, (t0)
	add	t0, t0, t1
	vs1r.v	v27, (t0)
	add	t0, t0, t1
	vs1r.v	v28, (t0)
	add	t0, t0, t1
	vs1r.v	v29, (t0)
	add	t0, t0, t1
	vs1r.v	v30, (t0)
	add	t0, t0, t1
	vs1r.v	v31, (t0)
999:
.endm

.macro rvv_restore base
	LOAD	t2, RVV_AREA_OFFSET(\base)
	beqz	t2, 999f
	/*
	 * whole-register restore 期间必须从元素 0 开始传输；真正的被中断位置
	 * 在所有寄存器内容恢复完之后再写回 vstart。
	 */
	csrw	vstart, zero
	LOAD	t0, RVV_VTYPE_OFFSET(t2)
	LOAD	t1, RVV_VL_OFFSET(t2)
	vsetvl	zero, t1, t0

	la	t1, g_rvv_vlenb
	LOAD	t1, 0(t1)
	addi	t0, t2, RVV_VREGS_OFFSET
	vl1r.v	v0, (t0)
	add	t0, t0, t1
	vl1r.v	v1, (t0)
	add	t0, t0, t1
	vl1r.v	v2, (t0)
	add	t0, t0, t1
	vl1r.v	v3, (t0)
	add	t0, t0, t1
	vl1r.v	v4, (t0)
	add	t0, t0, t1
	vl1r.v	v5, (t0)
	add	t0, t0, t1
	vl1r.v	v6, (t0)
	add	t0, t0, t1
	vl1r.v	v7, (t0)
	add	t0, t0, t1
	vl1r.v	v8, (t0)
	add	t0, t0, t1
	vl1r.v	v9, (t0)
	add	t0, t0, t1
	vl1r.v	v10, (t0)
	add	t0, t0, t1
	vl1r.v	v11, (t0)
	add	t0, t0, t1
	vl1r.v	v12, (t0)
	add	t0, t0, t1
	vl1r.v	v13, (t0)
	add	t0, t0, t1
	vl1r.v	v14, (t0)
	add	t0, t0, t1
	vl1r.v	v15, (t0)
	add	t0, t0, t1
	vl1r.v	v16, (t0)
	add	t0, t0, t1
	vl1r.v	v17, (t0)
	add	t0, t0, t1
	vl1r.v	v18, (t0)
	add	t0, t0, t1
	vl1r.v	v19, (t0)
	add	t0, t0, t1
	vl1r.v	v20, (t0)
	add	t0, t0, t1
	vl1r.v	v21, (t0)
	add	t0, t0, t1
	vl1r.v	v22, (t0)
	add	t0, t0, t1
	vl1r.v	v23, (t0)
	add	t0, t0, t1
	vl1r.v	v24, (t0)
	add	t0, t0, t1
	vl1r.v	v25, (t0)
	add	t0, t0, t1
	vl1r.v	v26, (t0)
	add	t0, t0, t1
	vl1r.v	v27, (t0)
	add	t0, t0, t1
	vl1r.v	v28, (t0)
	add	t0, t0, t1
	vl1r.v	v29, (t0)
	add	t0, t0, t1
	vl1r.v	v30, (t0)
	add	t0, t0, t1
	vl1r.v	v31, (t0)

	LOAD	t0, RVV_VSTART_OFFSET(t2)
	csrw	vstart, t0
	LOAD	t0, RVV_VCSR_OFFSET(t2)
	csrw	vcsr, t0
999:
.endm
#endif

.text

/*
 * 所有陷入都进入这里。sscratch 始终保存当前 hart 的 struct context *，
 * t6 通过 csrrw 临时换出作为保存/恢复基址。
 */
.globl trap_vector
.balign 4
trap_vector:
	csrrw	t6, sscratch, t6
	reg_save t6

	mv	t5, t6
	csrr	t6, sscratch
	STORE	t6, 30*SIZE_REG(t5)

	csrr	a0, sepc
	STORE	a0, 31*SIZE_REG(t5)
	csrr	a0, sstatus
	STORE	a0, 32*SIZE_REG(t5)

	csrw	sscratch, t5

#ifdef CONFIG_RVV
#ifndef CONFIG_RVV_CONTEXT_CORRUPT
#endif
#endif

	/* 从 U-mode 陷入时，尽快切到当前 hart 独立的内核 trap 栈。 */
	csrr	t0, sstatus
	andi	t0, t0, (1 << 8)
	bnez	t0, 1f
	la	sp, g_kernel_trap_stacks
	slli	t0, tp, 12
	add	sp, sp, t0
	li	t1, 4096
	add	sp, sp, t1
1:

#ifdef CONFIG_RVV
#ifndef CONFIG_RVV_CONTEXT_CORRUPT
#endif
#endif

	csrr	a0, sepc
	csrr	a1, scause
	csrr	a2, sscratch
	call	trap_handler

	csrw	sepc, a0

	csrr	t6, sscratch
	reg_restore t6
	sret

/*
 * void switch_to(struct context *next);
 * a0 = next
 *
 * 当前任务现场总是由 trap_vector 保存。
 * switch_to() 只装载“下一个任务”的上下文，并用该上下文中的 pc/status
 * 决定 sret 返回地址、返回模式和中断状态。
 */
.globl switch_to
.balign 4
switch_to:
	la	t2, g_last_switch_target
	slli	t3, tp, 3
	add	t2, t2, t3
	STORE	a0, 0(t2)
	csrci	sstatus, 0x2
	csrw	sscratch, a0
	LOAD	t0, 31*SIZE_REG(a0)
	csrw	sepc, t0
	LOAD	t0, 32*SIZE_REG(a0)
	li	t1, SSTATUS_SWITCH_MASK
	csrc	sstatus, t1
	and	t0, t0, t1
	csrs	sstatus, t0
#ifdef CONFIG_RVV
#ifndef CONFIG_RVV_CONTEXT_CORRUPT
	la	t2, g_rvv_switch_save_context
	slli	t3, tp, 3
	add	t2, t2, t3
	LOAD	t4, 0(t2)
	beqz	t4, 1f
	mv	t6, t4
	rvv_save t6
	mv	a0, t6
	call	sched_note_vector_save
1:
	la	t2, g_rvv_switch_restore_needed
	slli	t3, tp, 3
	add	t2, t2, t3
	LOAD	t4, 0(t2)
	beqz	t4, 1f
	csrr	t6, sscratch
	rvv_restore t6
	mv	a0, t6
	call	sched_note_vector_restore
1:
#endif
#endif
	csrr	t6, sscratch
	reg_restore t6
	sret

	.end
