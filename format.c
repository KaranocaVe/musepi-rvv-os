#include "os.h"

// 轻量级格式化核心，同时供内核 kprintf 和用户态 printf 使用。

static void buffer_putc(char *out, size_t capacity, size_t pos, char ch) {
  if (out != NULL && pos < capacity) {
    out[pos] = ch;
  }
}

static size_t emit_string(char *out, size_t capacity, size_t pos,
                          const char *text) {
  const char *s = text != NULL ? text : "(null)";

  while (*s != '\0') {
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
    magnitude = 0UL - (unsigned long)value;
  } else {
    magnitude = (unsigned long)value;
  }

  do {
    digits[count++] = (char)('0' + (magnitude % 10UL));
    magnitude /= 10UL;
  } while (magnitude != 0UL);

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
    char ch = (digit < 10UL) ? (char)('0' + digit)
                             : (char)('a' + digit - 10UL);

    buffer_putc(out, capacity, pos, ch);
    pos++;
  }

  return pos;
}

int vsnprintf(char *out, size_t capacity, const char *fmt, va_list args) {
  int in_format = 0;
  int use_long = 0;
  size_t pos = 0;

  if (fmt == NULL) {
    if (out != NULL && capacity > 0U) {
      out[0] = '\0';
    }
    return 0;
  }

  for (; *fmt != '\0'; fmt++) {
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
      pos = emit_hex(out, capacity, pos, va_arg(args, unsigned long), 1);
      in_format = 0;
      use_long = 0;
      break;
    case 'x':
      pos = emit_hex(out, capacity, pos,
                     use_long ? va_arg(args, unsigned long)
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

  if (out != NULL && capacity > 0U) {
    if (pos < capacity) {
      out[pos] = '\0';
    } else {
      out[capacity - 1U] = '\0';
    }
  }

  return (int)pos;
}
