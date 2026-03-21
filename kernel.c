#include "os.h"

/*
 * 这些初始化函数只在内核启动阶段调用一次，
 * 因此只在当前文件中显式声明。
 */
extern void uart_init(void);
extern void page_init(void);

void start_kernel(void) {
  uart_init();
  uart_puts("Hello, RVOS!\n");

  page_init();

  while (1) {
  }; // 停在这里，方便调试
}
