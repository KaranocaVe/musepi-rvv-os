#include "os.h"
#include "user_api.h"

#define USER_PRINTF_BUFFER_SIZE 256U

// 用户态 printf，格式化到用户栈缓冲后通过 write 系统调用输出。
int printf(const char *fmt, ...) {
  char buf[USER_PRINTF_BUFFER_SIZE];
  va_list args;
  int len;
  unsigned int count;

  va_start(args, fmt);
  len = vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);

  if (len < 0) {
    return len;
  }

  count = (unsigned int)len;
  if (count >= sizeof(buf)) {
    count = sizeof(buf) - 1U;
  }

  // 用户态 printf 不直接访问 UART，统一经 write 系统调用进入内核。
  (void)write(buf, count);
  return len;
}
