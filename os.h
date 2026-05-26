#ifndef __OS_H__
#define __OS_H__

#include <stdarg.h>
#include <stddef.h>

#include "platform.h"
#include "riscv.h"
#include "types.h"

// 串口与控制台输出。uart_read() 面向 read 系统调用，不绕过接收缓冲。
extern int uart_putc(char ch);
extern void uart_puts(const char *s);
extern int uart_getc(void);
extern int uart_read(char *buf, uint32_t count);
extern int uart_putc_raw(char ch);
extern void uart_puts_raw(const char *s);
extern void console_init(void);
extern void console_acquire(void);
extern void console_release(void);
extern reg_t boot_hartid(void);
extern volatile uint32_t g_boot_claim;
extern volatile uint32_t g_boot_release_flag;
extern uint8_t g_kernel_trap_stacks[MAXNUM_CPU][4096];

// 教学内核的轻量格式化输出，内核侧统一使用 kprintf。
extern int vsnprintf(char *out, size_t capacity, const char *fmt, va_list args);
extern int kprintf(const char *fmt, ...);
extern void panic(const char *message);

// 按字节粒度分配的内核堆。
extern void *kmalloc(size_t size);
extern void kfree(void *p);
extern void kmalloc_fragmentation_test(void);

// 任务管理。
typedef void (*task_entry_t)(void);

// 标记前台任务。只有前台任务可以通过 read 系统调用消费键盘输入。
#define TASK_FLAG_FOREGROUND 1U
#define TASK_FLAG_VECTOR 2U

enum sched_policy {
  SCHED_POLICY_BASELINE = 0,
  SCHED_POLICY_VECTOR_AWARE = 1,
};

struct task_stats {
  uint64_t run_cycles;
  uint32_t context_switches;
  uint32_t vector_saves;
  uint32_t vector_restores;
  uint32_t preemptions;
};

struct scheduler_stats {
  uint32_t total_switches;
  uint32_t vector_switches;
  uint64_t scheduler_cycles;
};

#define RVV_VECTOR_REGISTER_COUNT 32U
#define RVV_QEMU_VLENB 16U

#include "context_layout.h"

struct rvv_context {
  reg_t vl;
  reg_t vtype;
  reg_t vstart;
  reg_t vcsr;
  uint8_t vregs[RVV_VECTOR_REGISTER_COUNT][RVV_QEMU_VLENB]
      __attribute__((aligned(RVV_QEMU_VLENB)));
};

// trap_vector/switch_to 按此布局保存和恢复寄存器。
// gp/tp、pc 和 status 都属于接口契约，调整字段顺序必须同步 entry.S。
// RVV 状态作为同一 context 对象的追加扩展，保证 sscratch/boot/idle/task
// 全部共享一套保存区。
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
  reg_t status;
  struct rvv_context rvv;
};

_Static_assert(sizeof(struct rvv_context) == RVV_CONTEXT_SIZE_BYTES,
               "rvv context layout drifted");
_Static_assert(sizeof(struct context) == CONTEXT_SIZE_BYTES,
               "context layout drifted");

extern void sched_init(void);
extern void sched_init_hart(void);
extern void sched_start(void);
extern int sched_can_preempt(void);
extern int sched_set_policy(enum sched_policy policy);
extern enum sched_policy sched_get_policy(void);
extern const char *sched_policy_name(enum sched_policy policy);
extern void sched_reset_stats(void);
extern int sched_dump_stats(void);
extern void sched_get_scheduler_stats(struct scheduler_stats *stats);
extern int sched_get_task_stats(int task_id, struct task_stats *stats);
extern void schedule(void);
#ifdef CONFIG_RVV
extern int sched_rvv_context_enabled(void);
extern void sched_note_vector_save(struct context *context);
extern void sched_note_vector_restore(struct context *context);
extern int sched_rvv_context_corruption_mode(void);
#endif
extern int task_create(task_entry_t entry, uint32_t priority);
extern int task_create_with_flags(task_entry_t entry, uint32_t priority,
                                  uint32_t flags);
extern int task_current_is_foreground(void);
extern void task_yield(void);
extern void task_delay(volatile int count);

// 陷入与异常。
extern void trap_init(void);
extern void trap_test(void);
extern void timer_init(void);
extern void timer_handler(void);
extern void do_syscall(struct context *cxt);

// 软件定时器。
struct timer {
  void (*func)(void *arg);
  void *arg;
  uint32_t timeout_tick;
  uint32_t period_ticks;
};
extern struct timer *timer_create(void (*handler)(void *arg), void *arg,
                                  uint32_t timeout);
extern struct timer *timer_create_periodic(void (*handler)(void *arg),
                                           void *arg, uint32_t period);
extern void timer_delete(struct timer *timer);
extern uint32_t timer_tick_count(void);

// 自旋锁。
struct spinlock {
  volatile uint32_t locked;
  uint32_t irq_enabled;
  reg_t owner_hart;
};
extern void spinlock_init(struct spinlock *lock);
extern void spin_lock(struct spinlock *lock);
extern void spin_unlock(struct spinlock *lock);

// 外部中断与 UART 输入。
extern void plic_init(void);
extern int plic_claim(void);
extern void plic_complete(int irq);

#endif // __OS_H__
