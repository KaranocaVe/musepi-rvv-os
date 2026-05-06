#include "os.h"

// 初始化当前 hart 的 PLIC，使 UART0 外部中断可以进入机器模式。
void plic_init(void) {
  int hart = (int)r_tp();

  // 只打开 UART0 这一条外部中断源，后续命令行输入会经它送入内核。
  // priority=1 已足够让该中断在 QEMU virt 下生效。
  *(volatile uint32_t *)PLIC_PRIORITY(UART0_IRQ) = 1;
  *(volatile uint32_t *)PLIC_MENABLE(hart, UART0_IRQ) =
      (1U << (UART0_IRQ % 32));
  *(volatile uint32_t *)PLIC_MTHRESHOLD(hart) = 0;

  // 开启机器模式外部中断和全局中断。
  w_mie(r_mie() | MIE_MEIE);
  w_mstatus(r_mstatus() | MSTATUS_MIE);
}

// 领取当前 hart 待处理的 PLIC 中断号；无中断时返回 0。
int plic_claim(void) {
  int hart = (int)r_tp();

  return *(volatile uint32_t *)PLIC_MCLAIM(hart);
}

// 通知 PLIC 当前 hart 已处理完指定中断号。
void plic_complete(int irq) {
  int hart = (int)r_tp();

  *(volatile uint32_t *)PLIC_MCOMPLETE(hart) = (uint32_t)irq;
}
