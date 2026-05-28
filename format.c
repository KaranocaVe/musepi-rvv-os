#include "os.h"

// 轻量级格式化核心，同时供内核 kprintf 和用户态 printf 使用。

static void buffer_putc(char *out, size_t capacity, size_t pos, char ch) {
  if (out != NULL && pos < capacity) {
    out[pos] = ch;
  }
}

static size_t span_length(const char *text) {
  size_t len = 0U;

  while (text != NULL && text[len] != '\0') {
    len++;
  }
  return len;
}

static size_t emit_span(char *out, size_t capacity, size_t pos,
                        const char *text, size_t len) {
  for (size_t i = 0U; i < len; i++) {
    buffer_putc(out, capacity, pos, text[i]);
    pos++;
  }
  return pos;
}

static size_t emit_padding(char *out, size_t capacity, size_t pos, char pad,
                           size_t count) {
  for (size_t i = 0U; i < count; i++) {
    buffer_putc(out, capacity, pos, pad);
    pos++;
  }
  return pos;
}

static size_t emit_padded(char *out, size_t capacity, size_t pos,
                          const char *prefix, size_t prefix_len,
                          const char *body, size_t body_len, int width,
                          int left_align, int zero_pad) {
  size_t total_len = prefix_len + body_len;
  size_t pad_len = 0U;

  if (width > 0 && (size_t)width > total_len) {
    pad_len = (size_t)width - total_len;
  }

  if (left_align) {
    pos = emit_span(out, capacity, pos, prefix, prefix_len);
    pos = emit_span(out, capacity, pos, body, body_len);
    return emit_padding(out, capacity, pos, ' ', pad_len);
  }

  if (!zero_pad) {
    pos = emit_padding(out, capacity, pos, ' ', pad_len);
    pos = emit_span(out, capacity, pos, prefix, prefix_len);
    return emit_span(out, capacity, pos, body, body_len);
  }

  pos = emit_span(out, capacity, pos, prefix, prefix_len);
  pos = emit_padding(out, capacity, pos, '0', pad_len);
  return emit_span(out, capacity, pos, body, body_len);
}

static size_t emit_string(char *out, size_t capacity, size_t pos,
                          const char *text, int width, int left_align) {
  const char *s = text != NULL ? text : "(null)";
  size_t len = span_length(s);

  return emit_padded(out, capacity, pos, "", 0U, s, len, width, left_align, 0);
}

static size_t format_unsigned_value(char *digits, uint64_t value,
                                    unsigned int base, int fixed_width) {
  static const char alphabet[] = "0123456789abcdef";
  char reversed[32];
  size_t count = 0U;

  if (base < 2U || base > 16U) {
    digits[0] = '?';
    return 1U;
  }

  do {
    reversed[count++] = alphabet[value % (uint64_t)base];
    value /= (uint64_t)base;
  } while (value != 0U && count < sizeof(reversed));

  while ((int)count < fixed_width && count < sizeof(reversed)) {
    reversed[count++] = '0';
  }

  for (size_t i = 0U; i < count; i++) {
    digits[i] = reversed[count - 1U - i];
  }
  return count;
}

static size_t emit_unsigned(char *out, size_t capacity, size_t pos,
                            uint64_t value, unsigned int base,
                            int with_prefix, int fixed_width, int width,
                            int left_align, int zero_pad) {
  char digits[32];
  char prefix[2];
  size_t prefix_len = 0U;
  size_t body_len =
      format_unsigned_value(digits, value, base, fixed_width);

  if (with_prefix) {
    prefix[0] = '0';
    prefix[1] = (base == 16U) ? 'x' : '?';
    prefix_len = 2U;
  }

  return emit_padded(out, capacity, pos, prefix, prefix_len, digits, body_len,
                     width, left_align, zero_pad);
}

static size_t emit_signed(char *out, size_t capacity, size_t pos, long long value,
                          int width, int left_align, int zero_pad) {
  char digits[32];
  char sign_prefix[1];
  size_t prefix_len = 0U;
  uint64_t magnitude;
  size_t body_len;

  if (value < 0) {
    sign_prefix[0] = '-';
    prefix_len = 1U;
    magnitude = 0ULL - (uint64_t)value;
  } else {
    magnitude = (uint64_t)value;
  }

  body_len = format_unsigned_value(digits, magnitude, 10U, 0);
  return emit_padded(out, capacity, pos, sign_prefix, prefix_len, digits,
                     body_len, width, left_align, zero_pad);
}

static int parse_width(const char **cursor) {
  int width = 0;

  while (**cursor >= '0' && **cursor <= '9') {
    width = width * 10 + (**cursor - '0');
    (*cursor)++;
  }
  return width;
}

int vsnprintf(char *out, size_t capacity, const char *fmt, va_list args) {
  size_t pos = 0;
  const char *cursor = fmt;

  if (fmt == NULL) {
    if (out != NULL && capacity > 0U) {
      out[0] = '\0';
    }
    return 0;
  }

  while (*cursor != '\0') {
    int left_align = 0;
    int zero_pad = 0;
    int width = 0;
    int length = 0;
    char spec;

    if (*cursor != '%') {
      buffer_putc(out, capacity, pos, *cursor);
      pos++;
      cursor++;
      continue;
    }

    cursor++;
    if (*cursor == '\0') {
      buffer_putc(out, capacity, pos, '%');
      pos++;
      break;
    }

    while (*cursor == '-' || *cursor == '0') {
      if (*cursor == '-') {
        left_align = 1;
      } else if (*cursor == '0') {
        zero_pad = 1;
      }
      cursor++;
    }
    width = parse_width(&cursor);
    while (*cursor == 'l') {
      if (length < 2) {
        length++;
      }
      cursor++;
    }
    if (left_align) {
      zero_pad = 0;
    }
    if (*cursor == '\0') {
      buffer_putc(out, capacity, pos, '%');
      pos++;
      break;
    }

    spec = *cursor++;
    switch (spec) {
    case 'p':
      pos = emit_unsigned(out, capacity, pos, va_arg(args, unsigned long), 16U,
                          1, (int)(sizeof(unsigned long) * 2U), width,
                          left_align, zero_pad);
      break;
    case 'x':
      pos = emit_unsigned(out, capacity, pos,
                          length >= 2   ? va_arg(args, unsigned long long)
                          : length == 1 ? va_arg(args, unsigned long)
                                        : (unsigned long long)va_arg(args,
                                                                      unsigned int),
                          16U, 0, 0, width, left_align, zero_pad);
      break;
    case 'u':
      pos = emit_unsigned(out, capacity, pos,
                          length >= 2   ? va_arg(args, unsigned long long)
                          : length == 1 ? va_arg(args, unsigned long)
                                        : (unsigned long long)va_arg(args,
                                                                      unsigned int),
                          10U, 0, 0, width, left_align, zero_pad);
      break;
    case 'd':
      pos =
          emit_signed(out, capacity, pos,
                      length >= 2   ? va_arg(args, long long)
                      : length == 1 ? va_arg(args, long)
                                    : (long long)va_arg(args, int),
                      width, left_align, zero_pad);
      break;
    case 's':
      pos = emit_string(out, capacity, pos, va_arg(args, const char *), width,
                        left_align);
      break;
    case 'c': {
      char ch = (char)va_arg(args, int);

      pos = emit_padded(out, capacity, pos, "", 0U, &ch, 1U, width, left_align,
                        0);
      break;
    }
    case '%':
      buffer_putc(out, capacity, pos, '%');
      pos++;
      break;
    default:
      buffer_putc(out, capacity, pos, '%');
      pos++;
      buffer_putc(out, capacity, pos, spec);
      pos++;
      break;
    }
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
