#include "os.h"

#define TIMER_INTERRUPT_HZ 10U
#define TIMER_PRINT_INTERVAL_TICKS TIMER_INTERRUPT_HZ

static uint32_t g_timer_ticks = 0;
static uint32_t g_timer_interval_ticks = 0;
static uint64_t g_timer_next_deadline = 0;

static uint64_t clint_read_mtime(void) {
  volatile uint32_t *mtime_lo = (volatile uint32_t *)CLINT_MTIME;
  volatile uint32_t *mtime_hi = (volatile uint32_t *)(CLINT_MTIME + 4);
  uint32_t hi;
  uint32_t lo;

  /*
   * RV32 下读取 64 位 mtime 需要避免高低位跨越更新窗口。
   * 采用 hi-lo-hi 方案，直到两次高位读一致。
   */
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

  /*
   * RV32 下按 hi=max -> lo -> hi 的顺序写入，可避免写低位过程中
   * 短暂落入“比较值过小”状态而意外立即触发中断。
   */
  *mtimecmp_hi = 0xffffffffU;
  *mtimecmp_lo = (uint32_t)value;
  *mtimecmp_hi = (uint32_t)(value >> 32);
}

static uint32_t timer_calibrate_interval(uint32_t hz) {
  uint32_t interval;

  if (hz == 0U) {
    panic("timer hz must be non-zero");
  }

  /*
   * 以 CLINT timebase 为基准完成定时器“校准”。
   * 这里使用四舍五入，减少整除截断带来的累计偏差。
   */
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

static void timer_program_periodic_interrupt(void) {
  uint64_t now = clint_read_mtime();

  /*
   * 维持“固定周期的绝对 deadline”，而不是每次都从当前时刻重新加 interval。
   * 这样即便 ISR 本身有延迟，也不会把定时器频率逐步拖慢。
   */
  do {
    g_timer_next_deadline += (uint64_t)g_timer_interval_ticks;
  } while (g_timer_next_deadline <= now);

  clint_write_mtimecmp((int)r_mhartid(), g_timer_next_deadline);
}

void timer_init(void) {
  g_timer_ticks = 0;
  g_timer_interval_ticks = timer_calibrate_interval(TIMER_INTERRUPT_HZ);
  g_timer_next_deadline = 0;

  timer_arm_first_interrupt();

  /* 开启 machine timer interrupt。 */
  w_mie(r_mie() | MIE_MTIE);
  w_mstatus(r_mstatus() | MSTATUS_MIE);

  printf("timer: timebase=%dHz, interrupt=%dHz, interval=%d ticks\n",
         (int)CLINT_TIMEBASE_FREQ, (int)TIMER_INTERRUPT_HZ,
         (int)g_timer_interval_ticks);
}

void timer_handler(void) {
  g_timer_ticks++;

  if ((g_timer_ticks % TIMER_PRINT_INTERVAL_TICKS) == 0U) {
    printf("\n[timer] second=%d, tick=%d\n",
           (int)(g_timer_ticks / TIMER_PRINT_INTERVAL_TICKS),
           (int)g_timer_ticks);
  }

  timer_program_periodic_interrupt();
}
