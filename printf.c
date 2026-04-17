#include "os.h"

/*
 * 轻量级 printf：
 * 只支持当前实验需要的 %d / %x / %p / %s / %c / %l*。
 */

static char print_buffer[1000];

static void buffer_putc(char *out, size_t capacity, size_t pos, char ch) {
  if (out && pos < capacity) {
    out[pos] = ch;
  }
}

static size_t emit_string(char *out, size_t capacity, size_t pos,
                          const char *text) {
  const char *s = text ? text : "(null)";

  while (*s) {
    buffer_putc(out, capacity, pos, *s);
    pos++;
    s++;
  }

  return pos;
}

static size_t emit_decimal(char *out, size_t capacity, size_t pos, long value) {
  unsigned long magnitude;
  char digits[20];
  int count = 0;

  if (value < 0) {
    buffer_putc(out, capacity, pos, '-');
    pos++;
    magnitude = (unsigned long)(-value);
  } else {
    magnitude = (unsigned long)value;
  }

  do {
    digits[count++] = (char)('0' + (magnitude % 10));
    magnitude /= 10;
  } while (magnitude != 0);

  while (count > 0) {
    count--;
    buffer_putc(out, capacity, pos, digits[count]);
    pos++;
  }

  return pos;
}

static size_t emit_hex(char *out, size_t capacity, size_t pos,
                       unsigned long value, int with_prefix) {
  int width = (int)(sizeof(unsigned long) * 2U);

  if (with_prefix) {
    buffer_putc(out, capacity, pos, '0');
    pos++;
    buffer_putc(out, capacity, pos, 'x');
    pos++;
  }

  for (int i = width - 1; i >= 0; i--) {
    unsigned long digit = (value >> (i * 4)) & 0xFUL;
    char ch = (digit < 10) ? (char)('0' + digit) : (char)('a' + digit - 10);
    buffer_putc(out, capacity, pos, ch);
    pos++;
  }

  return pos;
}

static int format_to_buffer(char *out, size_t capacity, const char *fmt,
                            va_list args) {
  int in_format = 0;
  int use_long = 0;
  size_t pos = 0;

  for (; *fmt; fmt++) {
    if (!in_format) {
      if (*fmt == '%') {
        in_format = 1;
      } else {
        buffer_putc(out, capacity, pos, *fmt);
        pos++;
      }
      continue;
    }

    switch (*fmt) {
    case 'l':
      use_long = 1;
      break;
    case 'p':
      pos = emit_hex(out, capacity, pos, (unsigned long)va_arg(args, long), 1);
      in_format = 0;
      use_long = 0;
      break;
    case 'x':
      pos = emit_hex(out, capacity, pos,
                     use_long ? (unsigned long)va_arg(args, long)
                              : (unsigned long)va_arg(args, int),
                     0);
      in_format = 0;
      use_long = 0;
      break;
    case 'd':
      pos =
          emit_decimal(out, capacity, pos,
                       use_long ? va_arg(args, long) : (long)va_arg(args, int));
      in_format = 0;
      use_long = 0;
      break;
    case 's':
      pos = emit_string(out, capacity, pos, va_arg(args, const char *));
      in_format = 0;
      use_long = 0;
      break;
    case 'c':
      buffer_putc(out, capacity, pos, (char)va_arg(args, int));
      pos++;
      in_format = 0;
      use_long = 0;
      break;
    case '%':
      buffer_putc(out, capacity, pos, '%');
      pos++;
      in_format = 0;
      use_long = 0;
      break;
    default:
      buffer_putc(out, capacity, pos, '%');
      pos++;
      if (use_long) {
        buffer_putc(out, capacity, pos, 'l');
        pos++;
      }
      buffer_putc(out, capacity, pos, *fmt);
      pos++;
      in_format = 0;
      use_long = 0;
      break;
    }
  }

  if (in_format) {
    buffer_putc(out, capacity, pos, '%');
    pos++;
  }

  if (out && capacity > 0) {
    if (pos < capacity) {
      out[pos] = '\0';
    } else {
      out[capacity - 1] = '\0';
    }
  }

  return (int)pos;
}

static int uart_vprintf(const char *fmt, va_list args) {
  va_list count_args;
  va_list print_args;
  int size;

  console_acquire();

  va_copy(count_args, args);
  size = format_to_buffer(NULL, 0, fmt, count_args);
  va_end(count_args);

  if ((size_t)size + 1 > sizeof(print_buffer)) {
    uart_puts_raw("error: output string size overflow\n");
    while (1) {
    }
  }

  va_copy(print_args, args);
  format_to_buffer(print_buffer, (size_t)size + 1, fmt, print_args);
  va_end(print_args);

  uart_puts_raw(print_buffer);
  console_release();
  return size;
}

int printf(const char *fmt, ...) {
  int result;
  va_list args;

  va_start(args, fmt);
  result = uart_vprintf(fmt, args);
  va_end(args);

  return result;
}

void panic(const char *message) {
  console_acquire();
  uart_puts_raw("panic: ");
  uart_puts_raw(message != NULL ? message : "(null)");
  uart_puts_raw("\n");
  console_release();
  while (1) {
  }
}
