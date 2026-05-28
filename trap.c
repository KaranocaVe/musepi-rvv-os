#include "os.h"

extern void trap_vector(void);
extern void uart_isr(void);

#define INSTRUCTION_SIZE_32BIT 4U

// 第一个任务被调度前，陷入入口仍需要一个合法保存区。
// 之后 switch_to() 会把 sscratch 改成当前任务的 context 指针，
// trap_vector 和调度器始终共享同一份上下文布局契约。
struct context g_boot_context[MAXNUM_CPU];
reg_t g_last_switch_target[MAXNUM_CPU];
#ifdef CONFIG_RVV
struct context *g_rvv_live_context[MAXNUM_CPU];
struct context *g_rvv_switch_save_context[MAXNUM_CPU];
reg_t g_rvv_switch_restore_needed[MAXNUM_CPU];
reg_t g_rvv_vlenb;
reg_t g_rvv_context_bytes;
#endif

#define KERNEL_TRAP_STACK_SIZE 4096U

// U-mode 陷入必须尽快切到每 hart 独立的内核栈。
// 否则在 SMP 下，某个 hart 还在旧任务的用户栈上执行 trap/schedule，
// 另一个 hart 就可能已经把同一任务重新调度出去并复用那块用户栈。
uint8_t g_kernel_trap_stacks[MAXNUM_CPU][KERNEL_TRAP_STACK_SIZE]
    __attribute__((aligned(16)));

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
static void trigger_breakpoint(void) {
  asm volatile("ebreak\n");
}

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

// 初始化当前 hart 的陷入保存区和 stvec。
void trap_init(void) {
  reg_t hart = r_tp();

  if (hart >= MAXNUM_CPU) {
    panic("trap_init bad hart");
  }

  w_sscratch((reg_t)&g_boot_context[hart]);
  w_stvec((reg_t)trap_vector);
}

// C 级陷入处理入口，返回下一条要写入 sepc 的指令地址。
reg_t trap_handler(reg_t epc, reg_t cause, struct context *cxt) {
  reg_t return_pc = epc;
  reg_t cause_code = cause & MCAUSE_MASK_ECODE;
  reg_t tval = r_stval();

  if (cause & MCAUSE_MASK_INTERRUPT) {
    switch (cause_code) {
    case SCAUSE_SUPERVISOR_SOFTWARE_INTERRUPT:
      w_sip(r_sip() & ~SIP_SSIP);
      prof_note_timer_sample(epc);
      prof_note_sched_reason(2U);
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case SCAUSE_SUPERVISOR_TIMER_INTERRUPT:
      prof_note_timer_sample(epc);
      timer_handler();
      prof_note_sched_reason(3U);
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case SCAUSE_SUPERVISOR_EXTERNAL_INTERRUPT:
      external_interrupt_handler();
      break;
    default:
      kprintf("Unknown async exception! Code = %d\n", (int)cause_code);
      break;
    }
  } else {
    switch (cause_code) {
    case MCAUSE_ECALL_FROM_U_MODE:
    case MCAUSE_ECALL_FROM_S_MODE:
      do_syscall(cxt);
      return_pc += INSTRUCTION_SIZE_32BIT;
      break;
    case MCAUSE_STORE_ACCESS_FAULT:
    case MCAUSE_LOAD_ACCESS_FAULT:
    case MCAUSE_BREAKPOINT:
      // 实验中的触发指令都按 32 位指令编码，跳过 4 字节即可越过故障指令。
      kprintf("Exception! Code = %d epc=0x%lx tval=0x%lx tp=0x%lx\n",
              (int)cause_code, (unsigned long)epc, (unsigned long)tval,
              (unsigned long)cxt->tp);
      return_pc += INSTRUCTION_SIZE_32BIT;
      break;
    case MCAUSE_ILLEGAL_INSTRUCTION:
      kprintf("Exception! Code = %d epc=0x%lx tval=0x%lx tp=0x%lx\n",
              (int)cause_code, (unsigned long)epc, (unsigned long)tval,
              (unsigned long)cxt->tp);
      return_pc += INSTRUCTION_SIZE_32BIT;
      break;
    default:
      kprintf("Unhandled exception! hart=%d code=%d epc=%p tval=%p sscratch=%p "
              "last_switch=%p tp=%d\n",
              (int)r_tp(), (int)cause_code, (void *)epc, (void *)tval,
              (void *)cxt, (void *)g_last_switch_target[r_tp()], (int)cxt->tp);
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
