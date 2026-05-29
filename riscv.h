#ifndef __RISCV_H__
#define __RISCV_H__

#include "types.h"

#ifndef __riscv_xlen
#error "__riscv_xlen must be defined by the RISC-V toolchain"
#endif

#if __riscv_xlen != 64
#error "task only supports RV64 builds"
#endif

#define RISCV_XLEN __riscv_xlen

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

// 读取监督态状态寄存器 sstatus。
static inline reg_t r_sstatus(void) {
  reg_t x;

  asm volatile("csrr %0, sstatus" : "=r"(x));
  return x;
}

// 读取监督态地址转换和保护寄存器 satp。
static inline reg_t r_satp(void) {
  reg_t x;

  asm volatile("csrr %0, satp" : "=r"(x));
  return x;
}

// 写入监督态状态寄存器 sstatus。
static inline void w_sstatus(reg_t x) {
  asm volatile("csrw sstatus, %0" : : "r"(x));
}

// 写入监督态地址转换和保护寄存器 satp。
static inline void w_satp(reg_t x) {
  asm volatile("csrw satp, %0" : : "r"(x));
}

// 读取监督态异常返回地址 sepc。
static inline reg_t r_sepc(void) {
  reg_t x;

  asm volatile("csrr %0, sepc" : "=r"(x));
  return x;
}

// 写入监督态异常返回地址 sepc。
static inline void w_sepc(reg_t x) {
  asm volatile("csrw sepc, %0" : : "r"(x));
}

// 写入监督态 scratch 寄存器 sscratch。
static inline void w_sscratch(reg_t x) {
  asm volatile("csrw sscratch, %0" : : "r"(x));
}

// 写入监督态陷入向量寄存器 stvec。
static inline void w_stvec(reg_t x) {
  asm volatile("csrw stvec, %0" : : "r"(x));
}

// 读取监督态中断使能寄存器 sie。
static inline reg_t r_sie(void) {
  reg_t x;

  asm volatile("csrr %0, sie" : "=r"(x));
  return x;
}

// 写入监督态中断使能寄存器 sie。
static inline void w_sie(reg_t x) {
  asm volatile("csrw sie, %0" : : "r"(x));
}

// 读取监督态陷入原因寄存器 scause。
static inline reg_t r_scause(void) {
  reg_t x;

  asm volatile("csrr %0, scause" : "=r"(x));
  return x;
}

// 读取监督态陷入附加信息寄存器 stval。
static inline reg_t r_stval(void) {
  reg_t x;

  asm volatile("csrr %0, stval" : "=r"(x));
  return x;
}

// 读取监督态待处理中断寄存器 sip。
static inline reg_t r_sip(void) {
  reg_t x;

  asm volatile("csrr %0, sip" : "=r"(x));
  return x;
}

// 写入监督态待处理中断寄存器 sip。
static inline void w_sip(reg_t x) {
  asm volatile("csrw sip, %0" : : "r"(x));
}

// 读取 time 计数器。
static inline uint64_t r_time64(void) {
  uint64_t x;

  asm volatile("csrr %0, time" : "=r"(x));
  return x;
}

// 读取当前 hart 的向量寄存器字节宽度（VLEN/8）。
static inline reg_t r_vlenb(void) {
  reg_t x;

  asm volatile("csrr %0, vlenb" : "=r"(x));
  return x;
}

struct sbiret {
  long error;
  long value;
};

static inline struct sbiret sbi_ecall(long ext, long fid, long arg0, long arg1,
                                      long arg2, long arg3, long arg4,
                                      long arg5) {
  register long a0 asm("a0") = arg0;
  register long a1 asm("a1") = arg1;
  register long a2 asm("a2") = arg2;
  register long a3 asm("a3") = arg3;
  register long a4 asm("a4") = arg4;
  register long a5 asm("a5") = arg5;
  register long a6 asm("a6") = fid;
  register long a7 asm("a7") = ext;
  struct sbiret ret;

  asm volatile("ecall"
               : "+r"(a0), "+r"(a1)
               : "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a6), "r"(a7)
               : "memory");

  ret.error = a0;
  ret.value = a1;
  return ret;
}

#define SBI_EXT_TIME 0x54494d45L
#define SBI_EXT_TIME_SET_TIMER 0L
#define SBI_EXT_IPI 0x735049L
#define SBI_EXT_IPI_SEND_IPI 0L
#define SBI_EXT_HSM 0x48534dL
#define SBI_EXT_HSM_HART_START 0L
#define SBI_EXT_PMU 0x504D55L
#define SBI_EXT_PMU_COUNTER_CFG_MATCH 0x2L
#define SBI_EXT_PMU_COUNTER_START 0x3L
#define SBI_EXT_PMU_COUNTER_STOP 0x4L

#define SBI_PMU_EVENT_IDX_TYPE_OFFSET 16U
#define SBI_PMU_EVENT_TYPE_HW 0x0U
#define SBI_PMU_EVENT_TYPE_HW_CACHE 0x1U
#define SBI_PMU_HW_BRANCH_MISSES 6U
#define SBI_PMU_HW_STALLED_CYCLES_BACKEND 9U
#define SBI_PMU_HW_CACHE_L1D 0U
#define SBI_PMU_HW_CACHE_L1I 1U
#define SBI_PMU_HW_CACHE_OP_READ 0U
#define SBI_PMU_HW_CACHE_RESULT_MISS 1U
#define SBI_PMU_EVENT_HW_CACHE_OPS_RESULT 0x1U
#define SBI_PMU_EVENT_HW_CACHE_OPS_ID_OFFSET 1U
#define SBI_PMU_EVENT_HW_CACHE_ID_OFFSET 3U
#define SBI_PMU_CFG_FLAG_CLEAR_VALUE (1UL << 1)
#define SBI_PMU_STOP_FLAG_RESET (1UL << 0)

static inline uint64_t sbi_pmu_event_hw(unsigned long code) {
  return ((uint64_t)SBI_PMU_EVENT_TYPE_HW << SBI_PMU_EVENT_IDX_TYPE_OFFSET) |
         (uint64_t)code;
}

static inline uint64_t sbi_pmu_event_hw_cache(unsigned long cache_id,
                                              unsigned long op_id,
                                              unsigned long result_id) {
  return ((uint64_t)SBI_PMU_EVENT_TYPE_HW_CACHE
          << SBI_PMU_EVENT_IDX_TYPE_OFFSET) |
         ((uint64_t)cache_id << SBI_PMU_EVENT_HW_CACHE_ID_OFFSET) |
         ((uint64_t)op_id << SBI_PMU_EVENT_HW_CACHE_OPS_ID_OFFSET) |
         ((uint64_t)result_id & SBI_PMU_EVENT_HW_CACHE_OPS_RESULT);
}

static inline struct sbiret sbi_set_timer(uint64_t stime_value) {
  return sbi_ecall(SBI_EXT_TIME, SBI_EXT_TIME_SET_TIMER, (long)stime_value, 0,
                   0, 0, 0, 0);
}

static inline struct sbiret sbi_send_ipi(unsigned long hart_mask,
                                         unsigned long hart_base) {
  return sbi_ecall(SBI_EXT_IPI, SBI_EXT_IPI_SEND_IPI, (long)hart_mask,
                   (long)hart_base, 0, 0, 0, 0);
}

static inline struct sbiret sbi_hart_start(uint64_t hartid, uint64_t start_addr,
                                           uint64_t opaque) {
  return sbi_ecall(SBI_EXT_HSM, SBI_EXT_HSM_HART_START, (long)hartid,
                   (long)start_addr, (long)opaque, 0, 0, 0);
}

static inline struct sbiret sbi_pmu_ctr_cfg_match(unsigned long cidx_base,
                                                  unsigned long cidx_mask,
                                                  unsigned long flags,
                                                  unsigned long event_idx,
                                                  uint64_t event_data) {
  return sbi_ecall(SBI_EXT_PMU, SBI_EXT_PMU_COUNTER_CFG_MATCH, (long)cidx_base,
                   (long)cidx_mask, (long)flags, (long)event_idx,
                   (long)event_data, 0);
}

static inline struct sbiret sbi_pmu_ctr_start(unsigned long cidx_base,
                                              unsigned long cidx_mask,
                                              unsigned long flags,
                                              uint64_t initial_value) {
  return sbi_ecall(SBI_EXT_PMU, SBI_EXT_PMU_COUNTER_START, (long)cidx_base,
                   (long)cidx_mask, (long)flags, (long)initial_value, 0, 0);
}

static inline struct sbiret sbi_pmu_ctr_stop(unsigned long cidx_base,
                                             unsigned long cidx_mask,
                                             unsigned long flags) {
  return sbi_ecall(SBI_EXT_PMU, SBI_EXT_PMU_COUNTER_STOP, (long)cidx_base,
                   (long)cidx_mask, (long)flags, 0, 0, 0);
}

#define SSTATUS_SPP ((reg_t)1U << 8)
#define SSTATUS_SPIE ((reg_t)1U << 5)
#define SSTATUS_UPIE ((reg_t)1U << 4)
#define SSTATUS_SIE ((reg_t)1U << 1)
#define SSTATUS_UIE ((reg_t)1U << 0)

// Supervisor-level extension status fields follow the high-half layout from
// mstatus. VS is used by the V extension to track vector state dirtiness.
#define SSTATUS_VS_SHIFT 9
#define SSTATUS_VS_MASK ((reg_t)3U << SSTATUS_VS_SHIFT)
#define SSTATUS_VS_OFF ((reg_t)0U << SSTATUS_VS_SHIFT)
#define SSTATUS_VS_INITIAL ((reg_t)1U << SSTATUS_VS_SHIFT)
#define SSTATUS_VS_CLEAN ((reg_t)2U << SSTATUS_VS_SHIFT)
#define SSTATUS_VS_DIRTY ((reg_t)3U << SSTATUS_VS_SHIFT)

static inline reg_t sstatus_vs(reg_t status) {
  return status & SSTATUS_VS_MASK;
}

static inline reg_t sstatus_with_vs(reg_t status, reg_t vs) {
  return (status & ~SSTATUS_VS_MASK) | (vs & SSTATUS_VS_MASK);
}

#define SIE_SEIE ((reg_t)1U << 9)
#define SIE_STIE ((reg_t)1U << 5)
#define SIE_SSIE ((reg_t)1U << 1)

#define SIP_SSIP ((reg_t)1U << 1)

#define MCAUSE_MASK_INTERRUPT ((reg_t)1UL << (RISCV_XLEN - 1))
#define MCAUSE_MASK_ECODE (MCAUSE_MASK_INTERRUPT - (reg_t)1U)

#define SCAUSE_SUPERVISOR_SOFTWARE_INTERRUPT 1U
#define SCAUSE_SUPERVISOR_TIMER_INTERRUPT 5U
#define SCAUSE_SUPERVISOR_EXTERNAL_INTERRUPT 9U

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

#endif // __RISCV_H__
