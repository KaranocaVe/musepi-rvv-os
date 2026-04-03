#include "os.h"

void plic_init(void) {
  int hart = (int)r_tp();

  /*
   * 只打开 UART0 这一条外部中断源，后续命令行输入会经它送入内核。
   * priority=1 已足够让该中断在 QEMU virt 下生效。
   */
  *(volatile uint32_t *)PLIC_PRIORITY(UART0_IRQ) = 1;
  *(volatile uint32_t *)PLIC_MENABLE(hart, UART0_IRQ) =
      (1U << (UART0_IRQ % 32));
  *(volatile uint32_t *)PLIC_MTHRESHOLD(hart) = 0;

  /* 开启 machine external interrupt 和全局中断。 */
  w_mie(r_mie() | MIE_MEIE);
  w_mstatus(r_mstatus() | MSTATUS_MIE);
}

int plic_claim(void) {
  int hart = (int)r_tp();

  return *(volatile uint32_t *)PLIC_MCLAIM(hart);
}

void plic_complete(int irq) {
  int hart = (int)r_tp();

  *(volatile uint32_t *)PLIC_MCOMPLETE(hart) = (uint32_t)irq;
}
