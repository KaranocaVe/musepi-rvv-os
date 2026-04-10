#include "os.h"

#define TIMER_INTERRUPT_HZ 10U

static uint32_t g_timer_interval_ticks = 0;
static uint64_t g_timer_next_deadline = 0;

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

static void timer_program_deadline(uint64_t deadline) {
  int hart = (int)r_mhartid();

  g_timer_next_deadline = deadline;
  clint_write_mtimecmp(hart, deadline);
}

static void timer_arm_first_interrupt(void) {
  uint64_t now = clint_read_mtime();

  timer_program_deadline(now + (uint64_t)g_timer_interval_ticks);
}

void timer_init(void) {
  g_timer_interval_ticks = timer_calibrate_interval(TIMER_INTERRUPT_HZ);
  g_timer_next_deadline = 0;

  timer_arm_first_interrupt();

  w_mie(r_mie() | MIE_MTIE);
  w_mstatus(r_mstatus() | MSTATUS_MIE);
}

void timer_handler(void) {
  uint64_t now = clint_read_mtime();

  timer_program_deadline(now + (uint64_t)g_timer_interval_ticks);
}
