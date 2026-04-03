#ifndef __RISCV_H__
#define __RISCV_H__

#include "types.h"

static inline reg_t r_gp(void) {
  reg_t x;

  asm volatile("mv %0, gp" : "=r"(x));
  return x;
}

static inline reg_t r_tp(void) {
  reg_t x;

  asm volatile("mv %0, tp" : "=r"(x));
  return x;
}

static inline reg_t r_mhartid(void) {
  reg_t x;

  asm volatile("csrr %0, mhartid" : "=r"(x));
  return x;
}

static inline reg_t r_mstatus(void) {
  reg_t x;

  asm volatile("csrr %0, mstatus" : "=r"(x));
  return x;
}

static inline void w_mstatus(reg_t x) {
  asm volatile("csrw mstatus, %0" : : "r"(x));
}

static inline reg_t r_mepc(void) {
  reg_t x;

  asm volatile("csrr %0, mepc" : "=r"(x));
  return x;
}

static inline void w_mepc(reg_t x) {
  asm volatile("csrw mepc, %0" : : "r"(x));
}

static inline void w_mscratch(reg_t x) {
  asm volatile("csrw mscratch, %0" : : "r"(x));
}

static inline void w_mtvec(reg_t x) {
  asm volatile("csrw mtvec, %0" : : "r"(x));
}

static inline reg_t r_mie(void) {
  reg_t x;

  asm volatile("csrr %0, mie" : "=r"(x));
  return x;
}

static inline void w_mie(reg_t x) {
  asm volatile("csrw mie, %0" : : "r"(x));
}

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

#endif /* __RISCV_H__ */
