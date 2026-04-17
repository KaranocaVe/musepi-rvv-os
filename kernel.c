#include "os.h"

/*
 * 这些初始化函数只在内核启动阶段调用一次，
 * 因此只在当前文件中显式声明。
 */
extern void uart_init(void);
extern void page_init(void);
extern void os_main(void);
extern void user_hart_bootstrap_init(void);
extern void user_hart_bootstrap(reg_t hart);
extern int user_all_harts_bootstrapped(void);

#define ACTIVE_HARTS 3U

static void boot_secondary_harts(void) {
  for (uint32_t hart = 1; hart < ACTIVE_HARTS; hart++) {
    *(volatile uint32_t *)CLINT_MSIP(hart) = 1U;
  }
}

void secondary_hart_main(void) {
  user_hart_bootstrap(r_mhartid());

  while (1) {
    asm volatile("wfi");
  }
}

void start_kernel(void) {
  uart_init();
  console_init();

  page_init();
  trap_init();
  plic_init();
  timer_init();
  sched_init();
  user_hart_bootstrap_init();
  user_hart_bootstrap(0);
  boot_secondary_harts();
  while (!user_all_harts_bootstrapped()) {
  }
  os_main();
  sched_start();
  schedule();

  uart_puts("Would not go here!\n");
  while (1) {
  }; // 停在这里，方便调试
}
