#include "os.h"

/*
 * 这些初始化函数只在内核启动阶段调用一次，
 * 因此只在当前文件中显式声明。
 */
extern void uart_init(void);
extern void page_init(void);
extern void os_main(void);

#define ACTIVE_HARTS 3U

static void boot_secondary_harts(void) {
  for (uint32_t hart = 1; hart < ACTIVE_HARTS; hart++) {
    *(volatile uint32_t *)CLINT_MSIP(hart) = 1U;
  }
}

void secondary_hart_main(void) {
  trap_init();
  sched_init_hart();
  timer_init();
  schedule();
}

void start_kernel(void) {
  uart_init();
  console_init();
  uart_puts("Hello, World!\n");

  page_init();
  trap_init();
  sched_init();
  timer_init();
  plic_init();
  os_main();
  sched_start();
  boot_secondary_harts();
  schedule();

  uart_puts("Would not go here!\n");
  while (1) {
  }; // 停在这里，方便调试
}
