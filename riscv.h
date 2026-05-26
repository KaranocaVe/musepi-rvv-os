#ifndef __RISCV_H__
#define __RISCV_H__

#include "types.h"

#ifndef __riscv_xlen
#error "__riscv_xlen must be defined by the RISC-V toolchain"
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
static inline void w_satp(reg_t x) { asm volatile("csrw satp, %0" : : "r"(x)); }

// 读取监督态异常返回地址 sepc。
static inline reg_t r_sepc(void) {
  reg_t x;

  asm volatile("csrr %0, sepc" : "=r"(x));
  return x;
}

// 写入监督态异常返回地址 sepc。
static inline void w_sepc(reg_t x) { asm volatile("csrw sepc, %0" : : "r"(x)); }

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
static inline void w_sie(reg_t x) { asm volatile("csrw sie, %0" : : "r"(x)); }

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
static inline void w_sip(reg_t x) { asm volatile("csrw sip, %0" : : "r"(x)); }

// 读取 time 计数器。
static inline uint64_t r_time64(void) {
#if __riscv_xlen == 64
  uint64_t x;

  asm volatile("csrr %0, time" : "=r"(x));
  return x;
#else
  uint32_t hi0;
  uint32_t hi1;
  uint32_t lo;

  do {
    asm volatile("csrr %0, timeh" : "=r"(hi0));
    asm volatile("csrr %0, time" : "=r"(lo));
    asm volatile("csrr %0, timeh" : "=r"(hi1));
  } while (hi0 != hi1);

  return ((uint64_t)hi0 << 32) | lo;
#endif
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

#define SBI_EXT_0_1_SET_TIMER 0L
#define SBI_EXT_TIME 0x54494d45L
#define SBI_EXT_TIME_SET_TIMER 0L
#define SBI_EXT_HSM 0x48534dL
#define SBI_EXT_HSM_HART_START 0L

static inline struct sbiret sbi_set_timer(uint64_t stime_value) {
#ifdef CONFIG_PLATFORM_K1
  // K1 OpenSBI 不支持 SBI TIME 扩展，使用 legacy v0.1 接口。
  return sbi_ecall(SBI_EXT_0_1_SET_TIMER, 0, (long)stime_value, 0, 0, 0, 0, 0);
#elif __riscv_xlen == 32
  return sbi_ecall(SBI_EXT_TIME, SBI_EXT_TIME_SET_TIMER, (long)stime_value,
                   (long)(stime_value >> 32), 0, 0, 0, 0);
#else
  return sbi_ecall(SBI_EXT_TIME, SBI_EXT_TIME_SET_TIMER, (long)stime_value, 0,
                   0, 0, 0, 0);
#endif
}

static inline struct sbiret sbi_hart_start(uint64_t hartid, uint64_t start_addr,
                                           uint64_t opaque) {
#if __riscv_xlen == 32
  return sbi_ecall(SBI_EXT_HSM, SBI_EXT_HSM_HART_START, (long)hartid,
                   (long)start_addr, (long)(start_addr >> 32), (long)opaque,
                   (long)(opaque >> 32), 0);
#else
  return sbi_ecall(SBI_EXT_HSM, SBI_EXT_HSM_HART_START, (long)hartid,
                   (long)start_addr, (long)opaque, 0, 0, 0);
#endif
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
