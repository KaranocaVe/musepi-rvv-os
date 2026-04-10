#ifndef __OS_H__
#define __OS_H__

#include <stdarg.h>
#include <stddef.h>

#include "platform.h"
#include "riscv.h"
#include "types.h"

/* 串口输出 */
extern int uart_putc(char ch);
extern void uart_puts(const char *s);
extern int uart_getc(void);

/* 格式化输出 */
extern int printf(const char *fmt, ...);
extern void panic(const char *message);

/* 按字节粒度分配的内核堆 */
extern void *kmalloc(size_t size);
extern void kfree(void *p);
extern void kmalloc_fragmentation_test(void);

/* 任务管理 */
typedef void (*task_entry_t)(void);

struct context {
  reg_t ra;
  reg_t sp;
  reg_t gp;
  reg_t tp;
  reg_t t0;
  reg_t t1;
  reg_t t2;
  reg_t s0;
  reg_t s1;
  reg_t a0;
  reg_t a1;
  reg_t a2;
  reg_t a3;
  reg_t a4;
  reg_t a5;
  reg_t a6;
  reg_t a7;
  reg_t s2;
  reg_t s3;
  reg_t s4;
  reg_t s5;
  reg_t s6;
  reg_t s7;
  reg_t s8;
  reg_t s9;
  reg_t s10;
  reg_t s11;
  reg_t t3;
  reg_t t4;
  reg_t t5;
  reg_t t6;
  reg_t pc;
};

extern void sched_init(void);
extern void sched_start(void);
extern int sched_can_preempt(void);
extern void schedule(void);
extern int task_create(task_entry_t entry, uint32_t priority);
extern void task_yield(void);
extern void task_delay(volatile int count);

/* trap / exception */
extern void trap_init(void);
extern void trap_test(void);
extern void timer_init(void);
extern void timer_handler(void);

/* external interrupt / uart input */
extern void plic_init(void);
extern int plic_claim(void);
extern void plic_complete(int irq);

#endif /* __OS_H__ */
