#include "os.h"
#include "user_api.h"

#define USER_PRINTF_BUFFER_SIZE 256U
#define USER_SCAN_DEFAULT_WIDTH 127
enum console_edit_op {
  CONSOLE_EDIT_BEGIN = 1,
  CONSOLE_EDIT_UPDATE = 2,
  CONSOLE_EDIT_COMMIT = 3,
  CONSOLE_EDIT_ABORT = 4,
  CONSOLE_EDIT_CLEAR_SCREEN = 5,
};

// 简化 scanf 只支持一个字符的回退，足够处理 %s/%d 后遇到的分隔符。
static int g_scan_has_pushback = 0;
static char g_scan_pushback = '\0';

void *memcpy(void *dst, const void *src, unsigned int count) {
  unsigned char *out = (unsigned char *)dst;
  const unsigned char *in = (const unsigned char *)src;

  if (dst == NULL || src == NULL) {
    return dst;
  }
  for (unsigned int i = 0; i < count; i++) {
    out[i] = in[i];
  }
  return dst;
}

// 判断字符是否为 scanf 需要跳过的空白字符。
static int user_isspace(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' ||
         ch == '\v';
}

// 判断字符是否为十进制数字。
static int user_isdigit(char ch) {
  return ch >= '0' && ch <= '9';
}

// 把一个字符退回 scanf 输入流。
static void scan_unread_char(char ch) {
  g_scan_pushback = ch;
  g_scan_has_pushback = 1;
}

// 阻塞式读取一个字符；内核负责在 stdin 无数据时挂起并在串口到达后唤醒。
static int read_char_blocking(char *out) {
  int n;

  if (out == NULL) {
    return -1;
  }

  if (g_scan_has_pushback) {
    *out = g_scan_pushback;
    g_scan_has_pushback = 0;
    return 1;
  }

  do {
    n = read(0, out, 1U);
  } while (n == 0);

  return n;
}

// 读取下一个非空白字符。
static int scan_next_nonspace(char *out) {
  int n;

  do {
    n = read_char_blocking(out);
    if (n < 0) {
      return n;
    }
  } while (user_isspace(*out));

  return 1;
}

// 跳过输入流中的空白，并保留第一个非空白字符供后续匹配。
static int scan_skip_input_space(void) {
  char ch;

  do {
    if (read_char_blocking(&ch) < 0) {
      return -1;
    }
  } while (user_isspace(ch));

  // scanf 格式串中的空白只消费输入空白，不能吞掉第一个非空白字符。
  scan_unread_char(ch);
  return 0;
}

// 扫描一个字符串字段，最多写入 width 个普通字符并补 '\0'。
static int scan_string(char *dst, int width) {
  int count = 0;
  char ch;

  if (dst == NULL || width <= 0) {
    return -1;
  }

  if (scan_next_nonspace(&ch) < 0) {
    return -1;
  }

  while (!user_isspace(ch) && count < width) {
    dst[count] = ch;
    count++;
    if (count >= width) {
      break;
    }
    if (read_char_blocking(&ch) < 0) {
      return -1;
    }
  }

  if (count < width) {
    scan_unread_char(ch);
  }

  dst[count] = '\0';
  return count > 0 ? 1 : 0;
}

// 扫描一个十进制整数字段，成功匹配时写入 dst。
static int scan_decimal(int *dst, int width) {
  int sign = 1;
  int value = 0;
  int digits = 0;
  char ch;

  if (dst == NULL || width == 0) {
    return -1;
  }

  if (scan_next_nonspace(&ch) < 0) {
    return -1;
  }

  if ((ch == '-' || ch == '+') && width != 1) {
    sign = (ch == '-') ? -1 : 1;
    width--;
    if (read_char_blocking(&ch) < 0) {
      return -1;
    }
  }

  while (user_isdigit(ch) && width != 0) {
    value = value * 10 + (int)(ch - '0');
    digits++;
    width--;
    if (width == 0) {
      break;
    }
    if (read_char_blocking(&ch) < 0) {
      return -1;
    }
  }

  if (digits == 0) {
    scan_unread_char(ch);
    return 0;
  }

  if (width != 0) {
    scan_unread_char(ch);
  }

  *dst = value * sign;
  return 1;
}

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
  (void)write(1, buf, count);
  return len;
}

int puts(const char *s) {
  int len = 0;
  char buf[USER_PRINTF_BUFFER_SIZE];

  if (s == NULL) {
    return -1;
  }
  while (s[len] != '\0') {
    len++;
  }
  if ((unsigned int)len + 1U >= sizeof(buf)) {
    if (write(1, s, (unsigned int)len) < 0) {
      return -1;
    }
    return write(1, "\n", 1U);
  }
  for (int i = 0; i < len; i++) {
    buf[i] = s[i];
  }
  buf[len] = '\n';
  if (write(1, buf, (unsigned int)len + 1U) < 0) {
    return -1;
  }
  return len + 1;
}

int read_line(const char *prompt, char *buf, unsigned int cap) {
  unsigned int len = 0;

  if (buf == NULL || cap < 2U) {
    return -1;
  }
  if (console_edit(CONSOLE_EDIT_BEGIN, prompt != NULL ? prompt : "", 0U) != 0) {
    return -1;
  }

  while (1) {
    char ch = '\0';
    int n = read(0, &ch, 1U);

    if (n < 0) {
      (void)console_edit(CONSOLE_EDIT_ABORT, NULL, 0U);
      return -1;
    }
    if (n == 0) {
      continue;
    }

    if (ch == '\r') {
      continue;
    }
    if (ch == '\b' || ch == 0x7f) {
      if (len > 0U) {
        len--;
        (void)console_edit(CONSOLE_EDIT_UPDATE, buf, len);
      }
      continue;
    }
    if (ch == 0x15) {
      len = 0U;
      (void)console_edit(CONSOLE_EDIT_UPDATE, buf, len);
      continue;
    }
    if (ch == 0x17) {
      while (len > 0U && (buf[len - 1] == ' ' || buf[len - 1] == '\t')) {
        len--;
      }
      while (len > 0U && buf[len - 1] != ' ' && buf[len - 1] != '\t') {
        len--;
      }
      (void)console_edit(CONSOLE_EDIT_UPDATE, buf, len);
      continue;
    }
    if (ch == 0x0c) {
      (void)console_edit(CONSOLE_EDIT_CLEAR_SCREEN, NULL, 0U);
      continue;
    }
    if (ch == '\n') {
      buf[len] = '\0';
      (void)console_edit(CONSOLE_EDIT_COMMIT, NULL, 0U);
      return (int)len;
    }
    if (len + 1U < cap) {
      buf[len++] = ch;
      (void)console_edit(CONSOLE_EDIT_UPDATE, buf, len);
    }
  }
}

// 用户态读取 cycle 的轻量封装，便于后续 benchmark 代码统一调用。
uint64_t user_cycle_now(void) {
  return getcycle();
}

// 最小 scanf 实现：支持 %s/%d/%c、字段宽度、%% 和普通字符匹配。
// 不支持 scanset、长度修饰符、浮点和完整 EOF 语义。
int scanf(const char *fmt, ...) {
  va_list args;
  int matched = 0;

  if (fmt == NULL) {
    return -1;
  }

  va_start(args, fmt);
  while (*fmt != '\0') {
    if (user_isspace(*fmt)) {
      while (user_isspace(*fmt)) {
        fmt++;
      }
      if (scan_skip_input_space() < 0) {
        matched = (matched == 0) ? -1 : matched;
        break;
      }
      continue;
    }

    if (*fmt != '%') {
      char ch;
      if (read_char_blocking(&ch) < 0) {
        matched = -1;
        break;
      }
      if (ch != *fmt) {
        scan_unread_char(ch);
        break;
      }
      fmt++;
      continue;
    }

    fmt++;
    if (*fmt == '%') {
      char ch;
      if (read_char_blocking(&ch) < 0) {
        matched = -1;
        break;
      }
      if (ch != '%') {
        scan_unread_char(ch);
        break;
      }
      fmt++;
      continue;
    }

    int width = 0;
    while (user_isdigit(*fmt)) {
      width = width * 10 + (int)(*fmt - '0');
      fmt++;
    }

    switch (*fmt) {
    case 's': {
      char *dst = va_arg(args, char *);
      int limit = width > 0 ? width : USER_SCAN_DEFAULT_WIDTH;
      int ret = scan_string(dst, limit);
      if (ret <= 0) {
        matched = (ret < 0 && matched == 0) ? -1 : matched;
        va_end(args);
        return matched;
      }
      matched++;
      break;
    }
    case 'd': {
      int *dst = va_arg(args, int *);
      int ret = scan_decimal(dst, width > 0 ? width : -1);
      if (ret <= 0) {
        matched = (ret < 0 && matched == 0) ? -1 : matched;
        va_end(args);
        return matched;
      }
      matched++;
      break;
    }
    case 'c': {
      char *dst = va_arg(args, char *);
      int count = width > 0 ? width : 1;
      for (int i = 0; i < count; i++) {
        if (read_char_blocking(&dst[i]) < 0) {
          matched = (matched == 0) ? -1 : matched;
          va_end(args);
          return matched;
        }
      }
      matched++;
      break;
    }
    default:
      va_end(args);
      return matched;
    }
    fmt++;
  }
  va_end(args);

  return matched;
}
