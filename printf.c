#include "os.h"

static char print_buffer[1000];

// 在控制台锁保护下格式化并输出到 UART。
static int uart_vprintf(const char *fmt, va_list args) {
  va_list count_args;
  va_list print_args;
  int size;

  console_acquire();

  va_copy(count_args, args);
  size = vsnprintf(NULL, 0, fmt, count_args);
  va_end(count_args);

  if ((size_t)size + 1 > sizeof(print_buffer)) {
    uart_puts_raw("error: output string size overflow\n");
    while (1) {
    }
  }

  va_copy(print_args, args);
  vsnprintf(print_buffer, (size_t)size + 1, fmt, print_args);
  va_end(print_args);

  (void)console_write_locked(print_buffer, (uint32_t)size);
  console_release();
  return size;
}

// 内核格式化输出入口。
int kprintf(const char *fmt, ...) {
  int result;
  va_list args;

  va_start(args, fmt);
  result = uart_vprintf(fmt, args);
  va_end(args);

  return result;
}

// 打印 panic 信息并停机。
void panic(const char *message) {
  console_acquire();
  uart_puts_raw("panic: ");
  uart_puts_raw(message != NULL ? message : "(null)");
  uart_puts_raw("\n");
  console_release();
  while (1) {
  }
}
