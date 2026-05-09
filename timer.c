#include "os.h"

#define TIMER_INTERRUPT_HZ 10U
#define MAX_SOFTWARE_TIMERS 16

static uint32_t g_timer_ticks = 0;
static uint32_t g_timer_interval_ticks = 0;
static uint64_t g_timer_next_deadline[MAXNUM_CPU];
static struct timer g_timer_list[MAX_SOFTWARE_TIMERS];
static struct spinlock g_timer_lock;

// 读取 CLINT mtime 的 64 位当前值。
static uint64_t clint_read_mtime(void) {
  volatile uint32_t *mtime_lo = (volatile uint32_t *)CLINT_MTIME;
  volatile uint32_t *mtime_hi = (volatile uint32_t *)(CLINT_MTIME + 4);
  uint32_t hi;
  uint32_t lo;

  // RV32 上读取 64 位 mtime 需要确认高 32 位稳定，避免读到撕裂值。
  do {
    hi = *mtime_hi;
    lo = *mtime_lo;
  } while (hi != *mtime_hi);

  return ((uint64_t)hi << 32) | lo;
}

// 写入指定 hart 的 CLINT mtimecmp 比较值。
static void clint_write_mtimecmp(int hart, uint64_t value) {
  volatile uint32_t *mtimecmp_lo = (volatile uint32_t *)CLINT_MTIMECMP(hart);
  volatile uint32_t *mtimecmp_hi =
      (volatile uint32_t *)(CLINT_MTIMECMP(hart) + 4);

  // 先写高位为全 1，避免更新 64 位比较值过程中临时触发定时器中断。
  *mtimecmp_hi = 0xffffffffU;
  *mtimecmp_lo = (uint32_t)value;
  *mtimecmp_hi = (uint32_t)(value >> 32);
}

// 根据平台 timebase 计算目标中断频率对应的 tick 间隔。
static uint32_t timer_calibrate_interval(uint32_t hz) {
  uint32_t interval;

  if (hz == 0U) {
    panic("timer hz must be non-zero");
  }

  interval = (CLINT_TIMEBASE_FREQ + hz / 2U) / hz;
  if (interval == 0U) {
    panic("timer interval calibrated to zero");
  }

  return interval;
}

// 记录并写入指定 hart 的下一次定时器截止时间。
static void timer_program_deadline_for_hart(int hart, uint64_t deadline) {
  if (hart < 0 || hart >= MAXNUM_CPU) {
    panic("timer bad hart");
  }

  g_timer_next_deadline[hart] = deadline;
  clint_write_mtimecmp(hart, deadline);
}

// 为指定 hart 配置第一次定时器中断。
static void timer_arm_first_interrupt_for_hart(int hart) {
  uint64_t now = clint_read_mtime();

  timer_program_deadline_for_hart(hart, now + (uint64_t)g_timer_interval_ticks);
}

// 为当前 hart 重装下一次周期性硬件定时器中断。
static void timer_program_periodic_interrupt(void) {
  int hart = (int)r_mhartid();
  uint64_t now = clint_read_mtime();

  // 如果中断处理延迟较长，跳过已经过期的截止点，保持周期稳定。
  do {
    g_timer_next_deadline[hart] += (uint64_t)g_timer_interval_ticks;
  } while (g_timer_next_deadline[hart] <= now);

  clint_write_mtimecmp(hart, g_timer_next_deadline[hart]);
}

// 清空一个软件定时器槽位。
static void timer_slot_clear(struct timer *timer) {
  timer->func = NULL;
  timer->arg = NULL;
  timer->timeout_tick = 0U;
  timer->period_ticks = 0U;
}

// 初始化所有软件定时器槽位为空。
static void timer_list_init(void) {
  for (int i = 0; i < MAX_SOFTWARE_TIMERS; i++) {
    timer_slot_clear(&g_timer_list[i]);
  }
}

// 创建一次性或周期性软件定时器，成功时返回槽位指针。
static struct timer *timer_create_internal(void (*handler)(void *arg),
                                           void *arg, uint32_t timeout,
                                           uint32_t period_ticks) {
  struct timer *timer = NULL;

  if (handler == NULL || timeout == 0U) {
    return NULL;
  }

  spin_lock(&g_timer_lock);
  for (int i = 0; i < MAX_SOFTWARE_TIMERS; i++) {
    if (g_timer_list[i].func == NULL) {
      timer = &g_timer_list[i];
      timer->func = handler;
      timer->arg = arg;
      timer->timeout_tick = g_timer_ticks + timeout;
      timer->period_ticks = period_ticks;
      break;
    }
  }
  spin_unlock(&g_timer_lock);

  return timer;
}

// 取出一个已到期软件定时器的回调，避免持锁执行用户回调。
static int timer_take_expired(void (**handler)(void *arg), void **arg) {
  int found = 0;

  spin_lock(&g_timer_lock);
  for (int i = 0; i < MAX_SOFTWARE_TIMERS; i++) {
    struct timer *timer = &g_timer_list[i];
    uint32_t period_ticks;

    if (timer->func == NULL || g_timer_ticks < timer->timeout_tick) {
      continue;
    }

    *handler = timer->func;
    *arg = timer->arg;
    period_ticks = timer->period_ticks;

    if (period_ticks == 0U) {
      timer_slot_clear(timer);
    } else {
      // 周期定时器按 tick 补偿推进，避免处理延迟造成永久追赶。
      do {
        timer->timeout_tick += period_ticks;
      } while (timer->timeout_tick <= g_timer_ticks);
    }

    found = 1;
    break;
  }
  spin_unlock(&g_timer_lock);

  return found;
}

// 执行当前 tick 上所有已经到期的软件定时器回调。
static void timer_check_expired(void) {
  void (*handler)(void *arg);
  void *arg;

  while (timer_take_expired(&handler, &arg) != 0) {
    handler(arg);
  }
}

// 初始化当前 hart 的硬件定时器；hart0 同时初始化全局软件定时器状态。
void timer_init(void) {
  reg_t hart = r_mhartid();

  // 全局软件定时器状态只由 hart0 初始化；各 hart 仍各自配置 mtimecmp。
  if (hart == 0) {
    g_timer_ticks = 0;
    g_timer_interval_ticks = timer_calibrate_interval(TIMER_INTERRUPT_HZ);
    for (int i = 0; i < MAXNUM_CPU; i++) {
      g_timer_next_deadline[i] = 0;
    }
    spinlock_init(&g_timer_lock);
    timer_list_init();
  } else if (g_timer_interval_ticks == 0U) {
    panic("timer init order");
  }

  timer_arm_first_interrupt_for_hart((int)hart);

  w_mie(r_mie() | MIE_MTIE);
  w_mstatus(r_mstatus() | MSTATUS_MIE);
}

// 创建一次性软件定时器。
struct timer *timer_create(void (*handler)(void *arg), void *arg,
                           uint32_t timeout) {
  return timer_create_internal(handler, arg, timeout, 0U);
}

// 创建周期性软件定时器。
struct timer *timer_create_periodic(void (*handler)(void *arg), void *arg,
                                    uint32_t period) {
  return timer_create_internal(handler, arg, period, period);
}

// 删除软件定时器；NULL 参数会被忽略。
void timer_delete(struct timer *timer) {
  if (timer == NULL) {
    return;
  }

  spin_lock(&g_timer_lock);
  for (int i = 0; i < MAX_SOFTWARE_TIMERS; i++) {
    if (&g_timer_list[i] == timer) {
      timer_slot_clear(&g_timer_list[i]);
      break;
    }
  }
  spin_unlock(&g_timer_lock);
}

// 返回 hart0 维护的全局软件 tick 计数。
uint32_t timer_tick_count(void) { return g_timer_ticks; }

// 机器定时器中断处理函数，推进 tick 并重装当前 hart 的硬件定时器。
void timer_handler(void) {
  reg_t hart = r_mhartid();
  uint32_t current_tick;

  // tick 和软件定时器只在 hart0 推进，其他 hart 只负责重装本地硬件定时器。
  if (hart == 0) {
    spin_lock(&g_timer_lock);
    g_timer_ticks++;
    current_tick = g_timer_ticks;
    spin_unlock(&g_timer_lock);

    kprintf("tick: %d\n", (int)current_tick);

    timer_check_expired();
  }
  timer_program_periodic_interrupt();
}
