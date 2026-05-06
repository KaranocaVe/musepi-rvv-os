#ifndef __RISCV_H__
#define __RISCV_H__

#include "types.h"

// 返回当前全局指针寄存器 gp 的值。
static inline reg_t r_gp(void) {
  reg_t x;

  asm volatile("mv %0, gp" : "=r"(x));
  return x;
}

// 返回当前线程指针寄存器 tp 的值。
static inline reg_t r_tp(void) {
  reg_t x;

  asm volatile("mv %0, tp" : "=r"(x));
  return x;
}

// 返回当前 hart 的机器模式 hart id。
static inline reg_t r_mhartid(void) {
  reg_t x;

  asm volatile("csrr %0, mhartid" : "=r"(x));
  return x;
}

// 读取机器模式状态寄存器 mstatus。
static inline reg_t r_mstatus(void) {
  reg_t x;

  asm volatile("csrr %0, mstatus" : "=r"(x));
  return x;
}

// 写入机器模式状态寄存器 mstatus。
static inline void w_mstatus(reg_t x) {
  asm volatile("csrw mstatus, %0" : : "r"(x));
}

// 读取机器模式异常返回地址 mepc。
static inline reg_t r_mepc(void) {
  reg_t x;

  asm volatile("csrr %0, mepc" : "=r"(x));
  return x;
}

// 写入机器模式异常返回地址 mepc。
static inline void w_mepc(reg_t x) { asm volatile("csrw mepc, %0" : : "r"(x)); }

// 写入机器模式 scratch 寄存器 mscratch。
static inline void w_mscratch(reg_t x) {
  asm volatile("csrw mscratch, %0" : : "r"(x));
}

// 写入机器模式陷入向量寄存器 mtvec。
static inline void w_mtvec(reg_t x) {
  asm volatile("csrw mtvec, %0" : : "r"(x));
}

// 读取机器模式中断使能寄存器 mie。
static inline reg_t r_mie(void) {
  reg_t x;

  asm volatile("csrr %0, mie" : "=r"(x));
  return x;
}

// 写入机器模式中断使能寄存器 mie。
static inline void w_mie(reg_t x) { asm volatile("csrw mie, %0" : : "r"(x)); }

// 读取机器模式陷入原因寄存器 mcause。
static inline reg_t r_mcause(void) {
  reg_t x;

  asm volatile("csrr %0, mcause" : "=r"(x));
  return x;
}

#define MSTATUS_MPP (3U << 11)
#define MSTATUS_SPP (1U << 8)
#define MSTATUS_MPIE (1U << 7)
#define MSTATUS_SPIE (1U << 5)
#define MSTATUS_UPIE (1U << 4)
#define MSTATUS_MIE (1U << 3)
#define MSTATUS_SIE (1U << 1)
#define MSTATUS_UIE (1U << 0)

#define MIE_MEIE (1U << 11)
#define MIE_MTIE (1U << 7)
#define MIE_MSIE (1U << 3)

#define MCAUSE_MASK_INTERRUPT ((reg_t)0x80000000U)
#define MCAUSE_MASK_ECODE ((reg_t)0x7fffffffU)

#define MCAUSE_MACHINE_SOFTWARE_INTERRUPT 3U
#define MCAUSE_MACHINE_TIMER_INTERRUPT 7U
#define MCAUSE_MACHINE_EXTERNAL_INTERRUPT 11U

#define MCAUSE_INSTRUCTION_ADDRESS_MISALIGNED 0U
#define MCAUSE_INSTRUCTION_ACCESS_FAULT 1U
#define MCAUSE_ILLEGAL_INSTRUCTION 2U
#define MCAUSE_BREAKPOINT 3U
#define MCAUSE_LOAD_ADDRESS_MISALIGNED 4U
#define MCAUSE_LOAD_ACCESS_FAULT 5U
#define MCAUSE_STORE_ADDRESS_MISALIGNED 6U
#define MCAUSE_STORE_ACCESS_FAULT 7U
#define MCAUSE_ECALL_FROM_U_MODE 8U
#define MCAUSE_ECALL_FROM_S_MODE 9U
#define MCAUSE_ECALL_FROM_M_MODE 11U

#endif // __RISCV_H__
