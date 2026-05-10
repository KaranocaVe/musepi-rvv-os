#include "os.h"

extern void trap_vector(void);
extern void uart_isr(void);

#define INSTRUCTION_SIZE_32BIT 4U

// 第一个任务被调度前，陷入入口仍需要一个合法保存区。
// 之后 switch_to() 会把 mscratch 改成当前任务的 context 指针，
// trap_vector 和调度器始终共享同一份上下文布局契约。
#define INSTRUCTION_SIZE_32BIT 4U

// 第一个任务被调度前，陷入入口仍需要一个合法保存区。
// 之后 switch_to() 会把 mscratch 改成当前任务的 context 指针，
// trap_vector 和调度器始终共享同一份上下文布局契约。
static struct context g_boot_context[MAXNUM_CPU];

// 触发 store access fault，用于异常实验。
static void trigger_store_access_fault(void) {
  asm volatile("li t0, 0\n"
               "li t1, 100\n"
               "sw t1, 0(t0)\n"
               :
               :
               : "t0", "t1", "memory");
}

// 触发 load access fault，用于异常实验。
static void trigger_load_access_fault(void) {
  asm volatile("li t0, 0\n"
               "lw zero, 0(t0)\n"
               :
               :
               : "t0", "memory");
}

// 触发非法指令异常，用于异常实验。
static void trigger_illegal_instruction(void) {
  asm volatile(".word 0xffffffff\n");
}

// 触发断点异常，用于异常实验。
static void trigger_breakpoint(void) { asm volatile("ebreak\n"); }

// 处理 PLIC 外部中断，目前只接收 UART0 输入。
static void external_interrupt_handler(void) {
  int irq = plic_claim();

  if (irq == UART0_IRQ) {
    uart_isr();
  } else if (irq != 0) {
    kprintf("unexpected interrupt irq = %d\n", irq);
  }

  if (irq != 0) {
    plic_complete(irq);
  }
}

// 初始化当前 hart 的陷入保存区和 mtvec。
void trap_init(void) {
  reg_t hart = r_mhartid();

  if (hart >= MAXNUM_CPU) {
    panic("trap_init bad hart");
  }

  w_mscratch((reg_t)&g_boot_context[hart]);
  w_mtvec((reg_t)trap_vector);
}

// C 级陷入处理入口，返回下一条要写入 mepc 的指令地址。
reg_t trap_handler(reg_t epc, reg_t cause, struct context *cxt) {
  reg_t return_pc = epc;
  reg_t cause_code = cause & MCAUSE_MASK_ECODE;

  if (cause & MCAUSE_MASK_INTERRUPT) {
    switch (cause_code) {
    case MCAUSE_MACHINE_SOFTWARE_INTERRUPT:
      *(volatile uint32_t *)CLINT_MSIP(r_mhartid()) = 0;
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case MCAUSE_MACHINE_TIMER_INTERRUPT:
      timer_handler();
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case MCAUSE_MACHINE_EXTERNAL_INTERRUPT:
      external_interrupt_handler();
      break;
    default:
      kprintf("Unknown async exception! Code = %d\n", (int)cause_code);
      break;
    }
  } else {
    switch (cause_code) {
    case MCAUSE_ECALL_FROM_U_MODE:
    case MCAUSE_ECALL_FROM_M_MODE:
      // 正常用户任务走 U-mode ecall；保留 M-mode ecall 便于内核态调试
      // 同一系统调用分发路径。
      do_syscall(cxt);
      return_pc += INSTRUCTION_SIZE_32BIT;
      break;
    case MCAUSE_STORE_ACCESS_FAULT:
    case MCAUSE_LOAD_ACCESS_FAULT:
    case MCAUSE_ILLEGAL_INSTRUCTION:
    case MCAUSE_BREAKPOINT:
      // 实验中的触发指令都按 32 位指令编码，跳过 4 字节即可越过故障指令。
      kprintf("Exception! Code = %d\n", (int)cause_code);
      return_pc += INSTRUCTION_SIZE_32BIT;
      break;
    default:
      kprintf("Unhandled exception! Code = %d\n", (int)cause_code);
      panic("Unhandled synchronous exception");
      break;
    }
  }

  return return_pc;
}

// 依次触发实验要求的同步异常，并验证异常返回路径。
void trap_test(void) {
  trigger_store_access_fault();
  uart_puts("Yeah! I'm return back from store access fault!\n");

  trigger_load_access_fault();
  uart_puts("Yeah! I'm return back from load access fault!\n");

  trigger_illegal_instruction();
  uart_puts("Yeah! I'm return back from illegal instruction!\n");

  trigger_breakpoint();
  uart_puts("Yeah! I'm return back from breakpoint!\n");
}
