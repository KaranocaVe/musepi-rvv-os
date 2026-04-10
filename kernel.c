#include "os.h"

/*
 * 这些初始化函数只在内核启动阶段调用一次，
 * 因此只在当前文件中显式声明。
 */
extern void uart_init(void);
extern void page_init(void);
extern void os_main(void);

void start_kernel(void) {
  uart_init();
  uart_puts("Hello, World!\n");

  page_init();
  trap_init();
  plic_init();
  timer_init();
  sched_init();
  os_main();
  sched_start();
  schedule();

  uart_puts("Would not go here!\n");
  while (1) {
  }; // 停在这里，方便调试
}
