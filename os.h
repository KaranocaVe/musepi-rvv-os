#ifndef __OS_H__
#define __OS_H__

#include <stdarg.h>
#include <stddef.h>

#include "platform.h"
#include "types.h"

/* 串口输出 */
extern int uart_putc(char ch);
extern void uart_puts(const char *s);

/* 格式化输出 */
extern int printf(const char *fmt, ...);
extern void panic(const char *message);

/* 按字节粒度分配的内核堆 */
extern void *kmalloc(size_t size);
extern void kfree(void *p);
extern void kmalloc_fragmentation_test(void);

#endif /* __OS_H__ */
