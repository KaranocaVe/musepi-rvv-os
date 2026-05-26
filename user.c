#ifndef __riscv_xlen
#define __riscv_xlen 64
#endif

#include "os.h"
#include "user_api.h"

#define TASK_LOW_PRIORITY 1U
#define TASK_MID_PRIORITY 2U
#define TASK_HIGH_PRIORITY 4U

#define TASK_LOW_DELAY 360
#define TASK_MID_DELAY 280
#define TASK_HIGH_DELAY 220
#define TASK_REPORT_INTERVAL 16U
#define TASK_CMD_PRIORITY 8U

#ifndef TASK_PROFILE_NAME
#define TASK_PROFILE_NAME "unknown"
#endif

#ifndef TASK_USER_MODE
#define TASK_USER_MODE "benchmark"
#endif

enum user_mode {
  USER_MODE_BENCHMARK = 0,
  USER_MODE_LEGACY_INTERACTIVE = 1,
};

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

static void task_l1_a(void);
static void task_l2_a(void);
static void task_l4_a(void);

static const char *rvv_status(void) {
#ifdef CONFIG_RVV
  return "on";
#else
  return "off";
#endif
}

static const char *user_mode_name(enum user_mode mode) {
  return (mode == USER_MODE_LEGACY_INTERACTIVE) ? "interactive"
                                                 : "benchmark";
}

static int is_legacy_user_mode(void) {
  return TASK_USER_MODE[0] == 'l' || TASK_USER_MODE[0] == 'i';
}

static enum user_mode select_user_mode(void) {
  if (is_legacy_user_mode()) {
    return USER_MODE_LEGACY_INTERACTIVE;
  }

  return USER_MODE_BENCHMARK;
}

static void emit_ready_banner(enum user_mode mode) {
  kprintf("firstos-rvv ready profile=%s harts=%d rvv=%s mode=%s\n",
          TASK_PROFILE_NAME, (int)PLATFORM_ACTIVE_HARTS, rvv_status(),
          user_mode_name(mode));
}

// 创建任务失败时直接 panic，避免实验继续运行在不完整任务集上。
static void create_task_or_panic(task_entry_t entry, uint32_t priority,
                                 uint32_t flags) {
  if (task_create_with_flags(entry, priority, flags) != 0) {
    panic("task_create failed");
  }
}

// 软件定时器回调，输出定时器对应的提示信息。
static void alarm_callback(void *arg) {
  const struct alarm_spec *alarm = (const struct alarm_spec *)arg;

  if (alarm == NULL || alarm->message == NULL) {
    return;
  }

  // 定时器回调运行在内核陷入上下文，不是用户任务；这里必须走内核串口
  // 接口，不能通过用户态 write 系统调用。
  uart_puts(alarm->message);
}

// 创建一次性或周期性软件闹钟，失败时 panic。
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

// 后台 worker 任务，周期性打印 hart id 并验证后台 read 被拒绝。
static void worker_task(const char *name, uint32_t priority,
                        volatile int delay_count) {
  uint32_t local_counter = 0;
  int denied_reported = 0;

  printf("Task %s: Created! priority=%d\n", name, (int)priority);

  if (name != NULL && name[0] == 'L' && name[1] == '1' && name[2] == '-' &&
      name[3] == 'A' && name[4] == '\0') {
    user_emit_stats_contract_probe(name);
  }

  while (1) {
    char ignored;

    if (!denied_reported && read(&ignored, 1U) < 0) {
      printf("Task %s: background read denied\n", name);
      denied_reported = 1;
    }

    local_counter++;
    if (local_counter == 1U || (local_counter % TASK_REPORT_INTERVAL) == 0U) {
      unsigned int hart = 0;
      if (gethid(&hart) == 0) {
        printf("Task %s: Running on hart %d, local=%d\n", name, (int)hart,
               (int)local_counter);
      }
    }
    task_delay(delay_count);
  }
}

// 前台命令任务，循环读取并回显用户输入。
static void task_cmd(void) {
  char cmd_buf[128];
  unsigned int hart = 0;

  (void)gethid(&hart);
  printf("Hart %d: Task cmd Created!\n", (int)hart);

  while (1) {
    int matched;

    printf("What should I do? ");
    matched = scanf("%127s", cmd_buf);
    if (matched == 1) {
      int len = 0;

      while (cmd_buf[len] != '\0') {
        len++;
      }

      (void)gethid(&hart);
      printf("Hart %d: The cmd is %s (len=%d)\n", (int)hart, cmd_buf, len);
    }
  }
}

static void start_benchmark_tasks(void) {
  create_task_or_panic(task_l1_a, TASK_LOW_PRIORITY, 0U);
  create_task_or_panic(task_l2_a, TASK_MID_PRIORITY, 0U);
  create_task_or_panic(task_l4_a, TASK_HIGH_PRIORITY, 0U);
}

static void start_legacy_interactive_tasks(void) {
  create_task_or_panic(task_cmd, TASK_CMD_PRIORITY, TASK_FLAG_FOREGROUND);
  start_benchmark_tasks();
}

static void arm_demo_timers(void) {
  g_alarm_periodic_3.handle = create_alarm_or_panic(&g_alarm_periodic_3);
  g_alarm_oneshot_5.handle = create_alarm_or_panic(&g_alarm_oneshot_5);
  g_alarm_oneshot_7.handle = create_alarm_or_panic(&g_alarm_oneshot_7);
}

static void start_benchmark_first_flow(void) {
  arm_demo_timers();
  start_benchmark_tasks();
}

static void start_legacy_interactive_flow(void) {
  arm_demo_timers();
  start_legacy_interactive_tasks();
}

static void start_selected_user_mode(enum user_mode mode) {
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    start_legacy_interactive_flow();
    return;
  }

  start_benchmark_first_flow();
}

static void emit_mode_armed(enum user_mode mode) {
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    kprintf("legacy demo armed profile=%s mode=interactive tasks=4 prompt=on\n",
            TASK_PROFILE_NAME);
    return;
  }

  kprintf("benchmark demo armed profile=%s mode=benchmark tasks=3 prompt=off\n",
          TASK_PROFILE_NAME);
}

// 低优先级后台任务入口。
static void task_l1_a(void) {
  worker_task("L1-A", TASK_LOW_PRIORITY, TASK_LOW_DELAY);
}

// 中优先级后台任务入口。
static void task_l2_a(void) {
  worker_task("L2-A", TASK_MID_PRIORITY, TASK_MID_DELAY);
}

// 高优先级后台任务入口。
static void task_l4_a(void) {
  worker_task("L4-A", TASK_HIGH_PRIORITY, TASK_HIGH_DELAY);
}

// 实验任务入口，创建软件定时器和前后台任务。
void os_main(void) {
  enum user_mode mode = select_user_mode();

  emit_ready_banner(mode);
  start_selected_user_mode(mode);
  emit_mode_armed(mode);
}
