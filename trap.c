#include "os.h"

extern void trap_vector(void);
extern void uart_isr(void);

/*
 * Before the first task is scheduled, traps still need a valid save area.
 * The first switch_to() will later overwrite this with the boot kernel
 * context, so both trap entry and cooperative switching share one contract.
 */
static struct context g_boot_context[MAXNUM_CPU];

static void trigger_store_access_fault(void) {
  asm volatile(
      "li t0, 0\n"
      "li t1, 100\n"
      "sw t1, 0(t0)\n"
      :
      :
      : "t0", "t1", "memory");
}

static void trigger_load_access_fault(void) {
  asm volatile(
      "li t0, 0\n"
      "lw zero, 0(t0)\n"
      :
      :
      : "t0", "memory");
}

static void trigger_illegal_instruction(void) {
  asm volatile(".word 0xffffffff\n");
}

static void trigger_breakpoint(void) { asm volatile("ebreak\n"); }

static void external_interrupt_handler(void) {
  int irq = plic_claim();

  if (irq == UART0_IRQ) {
    uart_isr();
  } else if (irq != 0) {
    printf("unexpected interrupt irq = %d\n", irq);
  }

  if (irq != 0) {
    plic_complete(irq);
  }
}

void trap_init(void) {
  reg_t hart = r_mhartid();

  if (hart >= MAXNUM_CPU) {
    panic("trap_init bad hart");
  }

  w_mscratch((reg_t)&g_boot_context[hart]);
  w_mtvec((reg_t)trap_vector);
}

reg_t trap_handler(reg_t epc, reg_t cause) {
  reg_t return_pc = epc;
  reg_t cause_code = cause & MCAUSE_MASK_ECODE;

  if (cause & MCAUSE_MASK_INTERRUPT) {
    switch (cause_code) {
    case 3:
      *(volatile uint32_t *)CLINT_MSIP(r_mhartid()) = 0;
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case 7:
      timer_handler();
      if (sched_can_preempt()) {
        schedule();
      }
      break;
    case 11:
      external_interrupt_handler();
      break;
    default:
      printf("Unknown async exception! Code = %d\n", (int)cause_code);
      break;
    }
  } else {
    switch (cause_code) {
    case 7:
    case 5:
    case 2:
    case 3:
      /*
       * The lab triggers are all deliberately encoded as 32-bit instructions,
       * so skipping the faulting instruction by 4 bytes is correct here.
       */
      printf("Exception! Code = %d\n", (int)cause_code);
      return_pc += 4;
      break;
    default:
      printf("Unhandled exception! Code = %d\n", (int)cause_code);
      panic("Unhandled synchronous exception");
      break;
    }
  }

  return return_pc;
}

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
