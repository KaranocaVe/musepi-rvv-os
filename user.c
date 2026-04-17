#include "os.h"

#define TASK_LOW_PRIORITY 1U
#define TASK_MID_PRIORITY 2U
#define TASK_HIGH_PRIORITY 4U

#define TASK_LOW_DELAY 280
#define TASK_MID_DELAY 220
#define TASK_HIGH_DELAY 160
#define TASK_REPORT_INTERVAL 6U

struct alarm_spec {
  const char *message;
  uint32_t timeout_ticks;
  uint32_t period_ticks;
  struct timer *handle;
};

static struct alarm_spec g_alarm_periodic_3 = {
    "~~~~~~~~~software timer 3 ~~~~~~~~~~\n", 3U, 3U, NULL};
static struct alarm_spec g_alarm_oneshot_5 = {
    "~~~~~~~~~software timer 5 ~~~~~~~~~~\n", 5U, 0U, NULL};
static struct alarm_spec g_alarm_oneshot_7 = {
    "~~~~~~~~~software timer 7 ~~~~~~~~~~\n", 7U, 0U, NULL};

static void create_task_or_panic(task_entry_t entry, uint32_t priority) {
  if (task_create(entry, priority) != 0) {
    panic("task_create failed");
  }
}

static void alarm_callback(void *arg) {
  const struct alarm_spec *alarm = (const struct alarm_spec *)arg;

  if (alarm == NULL || alarm->message == NULL) {
    return;
  }

  uart_puts(alarm->message);
}

static struct timer *create_alarm_or_panic(struct alarm_spec *alarm) {
  struct timer *timer;

  if (alarm == NULL) {
    panic("alarm spec is null");
  }

  if (alarm->period_ticks != 0U) {
    timer = timer_create_periodic(alarm_callback, (void *)alarm,
                                  alarm->period_ticks);
  } else {
    timer = timer_create(alarm_callback, (void *)alarm, alarm->timeout_ticks);
  }

  if (timer == NULL) {
    panic("timer_create failed");
  }

  return timer;
}

static void worker_task(const char *name, uint32_t priority,
                        volatile int delay_count) {
  uint32_t local_counter = 0;

  printf("Task %s: Created! priority=%d\n", name, (int)priority);

  while (1) {
    reg_t hart = r_mhartid();

    local_counter++;
    if (local_counter == 1U ||
        (local_counter % TASK_REPORT_INTERVAL) == 0U) {
      printf("Task %s: Running on hart %ld, local=%d\n", name, (long)hart,
             (int)local_counter);
    }
    task_delay(delay_count);
  }
}

static void task_l1_a(void) {
  worker_task("L1-A", TASK_LOW_PRIORITY, TASK_LOW_DELAY);
}

static void task_l1_b(void) {
  worker_task("L1-B", TASK_LOW_PRIORITY, TASK_LOW_DELAY);
}

static void task_l2_a(void) {
  worker_task("L2-A", TASK_MID_PRIORITY, TASK_MID_DELAY);
}

static void task_l2_b(void) {
  worker_task("L2-B", TASK_MID_PRIORITY, TASK_MID_DELAY);
}

static void task_l4_a(void) {
  worker_task("L4-A", TASK_HIGH_PRIORITY, TASK_HIGH_DELAY);
}

static void task_l4_b(void) {
  worker_task("L4-B", TASK_HIGH_PRIORITY, TASK_HIGH_DELAY);
}

void os_main(void) {
  g_alarm_periodic_3.handle = create_alarm_or_panic(&g_alarm_periodic_3);
  g_alarm_oneshot_5.handle = create_alarm_or_panic(&g_alarm_oneshot_5);
  g_alarm_oneshot_7.handle = create_alarm_or_panic(&g_alarm_oneshot_7);

  create_task_or_panic(task_l1_a, TASK_LOW_PRIORITY);
  create_task_or_panic(task_l1_b, TASK_LOW_PRIORITY);
  create_task_or_panic(task_l2_a, TASK_MID_PRIORITY);
  create_task_or_panic(task_l2_b, TASK_MID_PRIORITY);
  create_task_or_panic(task_l4_a, TASK_HIGH_PRIORITY);
  create_task_or_panic(task_l4_b, TASK_HIGH_PRIORITY);

  printf("multi-hart scheduler ready: harts=%d, tasks=%d\n", 3, 6);
}
