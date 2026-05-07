#include "os.h"

// 这些初始化函数只在内核启动阶段调用一次，因此只在当前文件中显式声明。
extern void uart_init(void);
extern void page_init(void);
extern void os_main(void);

#define ACTIVE_HARTS 3U

// 通过 CLINT 软件中断唤醒参与实验的次级 hart。
static void boot_secondary_harts(void) {
  for (uint32_t hart = 1; hart < ACTIVE_HARTS; hart++) {
    *(volatile uint32_t *)CLINT_MSIP(hart) = 1U;
  }
}

// 次级 hart 的启动入口，完成本地陷入、调度和定时器初始化后进入调度器。
void secondary_hart_main(void) {
  trap_init();
  sched_init_hart();
  timer_init();
  schedule();
}

// 主 hart 的内核入口，完成全局初始化、创建任务并启动多 hart 调度。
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
  }; // 停在这里，方便调试。
}
