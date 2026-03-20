#ifndef __OS_H__
#define __OS_H__

#include <stdarg.h>
#include <stddef.h>

#include "platform.h"
#include "types.h"

/* UART */
extern int uart_putc(char ch);
extern void uart_puts(const char *s);

/* printf */
extern int printf(const char *fmt, ...);
extern void panic(const char *message);

/* 页式内存管理 */
extern void *page_alloc(int npages);
extern void page_free(void *p);

#endif /* __OS_H__ */
