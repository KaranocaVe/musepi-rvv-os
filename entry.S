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

	.section .text
	.globl switch_to
switch_to:
	/* a0 = next context, sscratch = current context */
	csrr	t6, sscratch
	beqz	t6, 1f
	reg_save t6
	STORE t6, 30*SIZE_REG(t6)

	csrr	t0, sepc
	STORE t0, 31*SIZE_REG(t6)
	csrr	t0, sstatus
	STORE t0, 32*SIZE_REG(t6)
#ifdef CONFIG_RVV
	andi	t1, t0, SSTATUS_VS_MASK
	beqz	t1, 1f
	rvv_save t6
	li	t1, SSTATUS_VS_DIRTY
	bne	t1, zero, 2f
2:
#endif
1:
	csrw	sscratch, a0

	LOAD	t0, 32*SIZE_REG(a0)
	li	t1, ~SSTATUS_SWITCH_MASK
	and	t2, t0, t1
	csrr	t3, sstatus
	and	t3, t3, t1
	or	t3, t3, t2
	csrw	sstatus, t3

#ifdef CONFIG_RVV
	andi	t1, t0, SSTATUS_VS_MASK
	beqz	t1, 3f
	rvv_restore a0
3:
#endif

	LOAD	t0, 31*SIZE_REG(a0)
	csrw	sepc, t0

	reg_restore a0
	sret

	.globl trap_vector
trap_vector:
	csrrw	t6, sscratch, t6
	beqz	t6, .Ltrap_noctx
	reg_save t6
	STORE t6, 30*SIZE_REG(t6)
	csrr	t0, sepc
	STORE t0, 31*SIZE_REG(t6)
	csrr	t0, sstatus
	STORE t0, 32*SIZE_REG(t6)
#ifdef CONFIG_RVV
	andi	t1, t0, SSTATUS_VS_MASK
	beqz	t1, .Ltrap_call
	rvv_save t6
#endif
.Ltrap_call:
	mv	a0, t6
	call kerneltrap
	csrw	sscratch, a0
	LOAD	t0, 32*SIZE_REG(a0)
	li	t1, ~SSTATUS_SWITCH_MASK
	and	t2, t0, t1
	csrr	t3, sstatus
	and	t3, t3, t1
	or	t3, t3, t2
	csrw	sstatus, t3
#ifdef CONFIG_RVV
	andi	t1, t0, SSTATUS_VS_MASK
	beqz	t1, .Ltrap_restore_done
	rvv_restore a0
.Ltrap_restore_done:
#endif
	LOAD	t0, 31*SIZE_REG(a0)
	csrw	sepc, t0
	reg_restore a0
	sret

.Ltrap_noctx:
	call kerneltrap_panic
	j .Ltrap_noctx
