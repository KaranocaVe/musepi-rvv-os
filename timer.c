#include "os.h"

#define TIMER_INTERRUPT_HZ 10U
#define MAX_SOFTWARE_TIMERS 16

static uint32_t g_timer_ticks = 0;
static uint32_t g_timer_interval_ticks = 0;
static uint64_t g_timer_next_deadline[MAXNUM_CPU];
static struct timer g_timer_list[MAX_SOFTWARE_TIMERS];
static struct spinlock g_timer_lock;

static uint64_t clint_read_mtime(void) {
  volatile uint32_t *mtime_lo = (volatile uint32_t *)CLINT_MTIME;
  volatile uint32_t *mtime_hi = (volatile uint32_t *)(CLINT_MTIME + 4);
  uint32_t hi;
  uint32_t lo;

  do {
    hi = *mtime_hi;
    lo = *mtime_lo;
  } while (hi != *mtime_hi);

  return ((uint64_t)hi << 32) | lo;
}

static void clint_write_mtimecmp(int hart, uint64_t value) {
  volatile uint32_t *mtimecmp_lo = (volatile uint32_t *)CLINT_MTIMECMP(hart);
  volatile uint32_t *mtimecmp_hi =
      (volatile uint32_t *)(CLINT_MTIMECMP(hart) + 4);

  *mtimecmp_hi = 0xffffffffU;
  *mtimecmp_lo = (uint32_t)value;
  *mtimecmp_hi = (uint32_t)(value >> 32);
}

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

static void timer_program_deadline_for_hart(int hart, uint64_t deadline) {
  if (hart < 0 || hart >= MAXNUM_CPU) {
    panic("timer bad hart");
  }

  g_timer_next_deadline[hart] = deadline;
  clint_write_mtimecmp(hart, deadline);
}

static void timer_arm_first_interrupt_for_hart(int hart) {
  uint64_t now = clint_read_mtime();

  timer_program_deadline_for_hart(hart, now + (uint64_t)g_timer_interval_ticks);
}

static void timer_program_periodic_interrupt(void) {
  int hart = (int)r_mhartid();
  uint64_t now = clint_read_mtime();

  do {
    g_timer_next_deadline[hart] += (uint64_t)g_timer_interval_ticks;
  } while (g_timer_next_deadline[hart] <= now);

  clint_write_mtimecmp(hart, g_timer_next_deadline[hart]);
}

static void timer_slot_clear(struct timer *timer) {
  timer->func = NULL;
  timer->arg = NULL;
  timer->timeout_tick = 0U;
  timer->period_ticks = 0U;
}

static void timer_list_init(void) {
  for (int i = 0; i < MAX_SOFTWARE_TIMERS; i++) {
    timer_slot_clear(&g_timer_list[i]);
  }
}

static struct timer *timer_create_internal(void (*handler)(void *arg), void *arg,
                                           uint32_t timeout,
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

static void timer_check_expired(void) {
  void (*handler)(void *arg);
  void *arg;

  while (timer_take_expired(&handler, &arg) != 0) {
    handler(arg);
  }
}

void timer_init(void) {
  reg_t hart = r_mhartid();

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

struct timer *timer_create(void (*handler)(void *arg), void *arg,
                           uint32_t timeout) {
  return timer_create_internal(handler, arg, timeout, 0U);
}

struct timer *timer_create_periodic(void (*handler)(void *arg), void *arg,
                                    uint32_t period) {
  return timer_create_internal(handler, arg, period, period);
}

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

uint32_t timer_tick_count(void) { return g_timer_ticks; }

void timer_handler(void) {
  reg_t hart = r_mhartid();
  uint32_t current_tick;

  if (hart == 0) {
    spin_lock(&g_timer_lock);
    g_timer_ticks++;
    current_tick = g_timer_ticks;
    spin_unlock(&g_timer_lock);

    printf("tick: %d\n", (int)current_tick);

    timer_check_expired();
  }
  timer_program_periodic_interrupt();
}
