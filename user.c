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
#define RVV_TEST_PRIORITY 3U
#define RVV_TEST_DELAY 64
#define RVV_TEST_ITERATIONS 32U
#define RVV_TEST_VECTOR_LANES 4U
#define RVV_TEST_ROUNDS_PER_ITERATION 8U
#define HPC_WORKER_PRIORITY TASK_HIGH_PRIORITY
#define HPC_LAUNCHER_PRIORITY TASK_MID_PRIORITY

#if PLATFORM_ACTIVE_HARTS >= 8
#define HPC_SMOKE_WORKERS 7
#elif PLATFORM_ACTIVE_HARTS > 1
#define HPC_SMOKE_WORKERS (PLATFORM_ACTIVE_HARTS - 1)
#else
#define HPC_SMOKE_WORKERS 1
#endif

#ifndef TASK_PROFILE_NAME
#define TASK_PROFILE_NAME "unknown"
#endif

#ifndef TASK_BENCH_WARMUP
#define TASK_BENCH_WARMUP 1
#endif

#ifndef TASK_BENCH_SAMPLES
#define TASK_BENCH_SAMPLES 5
#endif

#ifndef TASK_USER_MODE
#define TASK_USER_MODE "shell"
#endif

#ifndef TASK_SCHED_POLICY_NAME
#define TASK_SCHED_POLICY_NAME "baseline"
#endif

enum user_mode {
  USER_MODE_SHELL = 0,
  USER_MODE_BENCHMARK = 1,
  USER_MODE_LEGACY_INTERACTIVE = 2,
  USER_MODE_HPC_SMOKE = 3,
  USER_MODE_SCHED_COMPARE = 4,
};

#define SCHED_COMPARE_VECTOR_TASKS 9
#define SCHED_COMPARE_SCALAR_TASKS 3
#define SCHED_COMPARE_PHASES 2
#define SCHED_COMPARE_MAX_TASKS 16

struct alarm_spec {
  const char *message;
  uint32_t timeout_ticks;
  uint32_t period_ticks;
  struct timer *handle;
};

struct hpc_dot_job;

static struct alarm_spec g_alarm_periodic_3 = {
    "~~~~~~~~~software timer 3 ~~~~~~~~~~\n", 3U, 3U, NULL};
static struct alarm_spec g_alarm_oneshot_5 = {
    "~~~~~~~~~software timer 5 ~~~~~~~~~~\n", 5U, 0U, NULL};
static struct alarm_spec g_alarm_oneshot_7 = {
    "~~~~~~~~~software timer 7 ~~~~~~~~~~\n", 7U, 0U, NULL};

static void task_l1_a(void);
static void task_l2_a(void);
static void task_l4_a(void);
static void task_shell(void);
static void hpc_bench_init_jobs(void);
static void hpc_vecadd_prepare_inputs(void);
static void hpc_saxpy_prepare_inputs(void);
static void hpc_stencil_prepare_inputs(void);
static void hpc_dot_prepare_inputs(void);
static void hpc_matvec_prepare_inputs(void);
static void vecadd_scalar_kernel_range(int worker_id, int begin, int end,
                                       void *arg);
static void saxpy_scalar_kernel_range(int worker_id, int begin, int end,
                                      void *arg);
static void stencil_scalar_kernel_range(int worker_id, int begin, int end,
                                        void *arg);
static int dot_scalar_run(struct hpc_dot_job *job);
static void matvec_scalar_kernel_range(int worker_id, int begin, int end,
                                       void *arg);
#ifdef CONFIG_RVV
static void task_prog_hpc(void);
static void task_prog_schedcmp(void);
static int run_hpc_bench_once(void);
static int run_sched_compare_once(void);
static int spawn_internal_program(const char *prog);
static void task_rvv_a(void);
static void task_rvv_b(void);
static void task_rvv_c(void);
static void task_rvv_d(void);
static void task_rvv_e(void);
static void task_rvv_f(void);
static void task_rvv_g(void);
static void task_rvv_h(void);
static void task_rvv_i(void);
static void task_rvv_reporter(void);
static void task_hpc_worker_0(void);
static void task_hpc_worker_1(void);
static void task_hpc_worker_2(void);
static void task_hpc_worker_3(void);
static void task_hpc_worker_4(void);
static void task_hpc_worker_5(void);
static void task_hpc_worker_6(void);
static void task_hpc_worker_7(void);
static void task_hpc_launcher(void);
static void task_sched_compare_rvv_a(void);
static void task_sched_compare_rvv_b(void);
static void task_sched_compare_rvv_c(void);
static void task_sched_compare_rvv_d(void);
static void task_sched_compare_rvv_e(void);
static void task_sched_compare_rvv_f(void);
static void task_sched_compare_rvv_g(void);
static void task_sched_compare_rvv_h(void);
static void task_sched_compare_rvv_i(void);
static void task_sched_compare_scalar_l1(void);
static void task_sched_compare_scalar_l2(void);
static void task_sched_compare_scalar_l4(void);
#endif

enum user_program_id {
  USER_PROG_ECHO = 0,
  USER_PROG_SPIN = 1,
  USER_PROG_CAT = 2,
  USER_PROG_WRITEFILE = 3,
  USER_PROG_BENCH = 4,
#ifdef CONFIG_RVV
  USER_PROG_HPC = 5,
  USER_PROG_SCHEDCMP = 6,
  USER_PROG_HPCW0 = 7,
  USER_PROG_HPCW1 = 8,
  USER_PROG_HPCW2 = 9,
  USER_PROG_HPCW3 = 10,
  USER_PROG_HPCW4 = 11,
  USER_PROG_HPCW5 = 12,
  USER_PROG_HPCW6 = 13,
  USER_PROG_HPCW7 = 14,
  USER_PROG_CMPRVVA = 15,
  USER_PROG_CMPRVVB = 16,
  USER_PROG_CMPRVVC = 17,
  USER_PROG_CMPRVVD = 18,
  USER_PROG_CMPRVVE = 19,
  USER_PROG_CMPRVVF = 20,
  USER_PROG_CMPRVVG = 21,
  USER_PROG_CMPRVVH = 22,
  USER_PROG_CMPRVVI = 23,
  USER_PROG_CMPL1 = 24,
  USER_PROG_CMPL2 = 25,
  USER_PROG_CMPL4 = 26,
#endif
};

struct user_program_spec {
  int program_id;
  const char *name;
  const char *path;
  const char *stub_text;
};

#define HPC_SMOKE_LENGTH 1024
#define HPC_SMOKE_GRAIN 128
#define HPC_VECADD_LENGTH 4096
#define HPC_VECADD_GRAIN 256
#define HPC_SAXPY_LENGTH 4096
#define HPC_SAXPY_GRAIN 256
#define HPC_SAXPY_ALPHA 7
#define HPC_STENCIL_LENGTH 4096
#define HPC_STENCIL_GRAIN 256
#define HPC_DOT_LENGTH 4096
#define HPC_DOT_GRAIN 512
#define HPC_MATVEC_ROWS 256
#define HPC_MATVEC_COLS 512
#define HPC_MATVEC_GRAIN 16
struct hpc_vecadd_job {
  int *dst;
  const int *lhs;
  const int *rhs;
};

struct hpc_saxpy_job {
  int *dst;
  const int *x;
  const int *y;
  int alpha;
};

struct hpc_stencil_job {
  int *dst;
  const int *src;
};

struct hpc_dot_job {
  const int *lhs;
  const int *rhs;
  int *partials;
};

struct hpc_matvec_job {
  int *dst;
  const int *matrix;
  const int *vec;
  int cols;
};

#ifdef CONFIG_RVV
extern void vecadd_rvv_kernel_range(int worker_id, int begin, int end,
                                    void *arg);
extern void saxpy_rvv_kernel_range(int worker_id, int begin, int end,
                                   void *arg);
extern void stencil_rvv_kernel_range(int worker_id, int begin, int end,
                                     void *arg);
extern int dot_rvv_kernel_range(int worker_id, int begin, int end, void *arg);
extern void matvec_rvv_kernel_range(int worker_id, int begin, int end,
                                    void *arg);
extern reg_t rvv_probe_expected_lane1(int fill_value);
extern reg_t rvv_probe_expected_lane2(int fill_value);
extern reg_t rvv_probe_expected_lane3(int fill_value);
extern void rvv_probe_seed_registers(int fill_value);
extern int rvv_probe_validate_registers(int fill_value);
struct hpc_smoke_state {
  volatile uint32_t touched[HPC_SMOKE_LENGTH];
  volatile uint32_t chunks_completed;
  volatile uint32_t participating_workers;
  volatile uint32_t worker_seen[HPC_SMOKE_WORKERS];
};

static struct hpc_smoke_state g_hpc_smoke_state;
static int g_hpc_vecadd_a[HPC_VECADD_LENGTH];
static int g_hpc_vecadd_b[HPC_VECADD_LENGTH];
static int g_hpc_vecadd_scalar_out[HPC_VECADD_LENGTH];
static int g_hpc_vecadd_rvv_out[HPC_VECADD_LENGTH];
static int g_hpc_vecadd_parallel_out[HPC_VECADD_LENGTH];
static int g_hpc_saxpy_x[HPC_SAXPY_LENGTH];
static int g_hpc_saxpy_y[HPC_SAXPY_LENGTH];
static int g_hpc_saxpy_scalar_out[HPC_SAXPY_LENGTH];
static int g_hpc_saxpy_rvv_out[HPC_SAXPY_LENGTH];
static int g_hpc_saxpy_parallel_out[HPC_SAXPY_LENGTH];
static int g_hpc_stencil_in[HPC_STENCIL_LENGTH];
static int g_hpc_stencil_scalar_out[HPC_STENCIL_LENGTH];
static int g_hpc_stencil_rvv_out[HPC_STENCIL_LENGTH];
static int g_hpc_stencil_parallel_out[HPC_STENCIL_LENGTH];
static int g_hpc_dot_a[HPC_DOT_LENGTH];
static int g_hpc_dot_b[HPC_DOT_LENGTH];
static int g_hpc_dot_partials[HPC_SMOKE_WORKERS];
static int g_hpc_matvec_matrix[HPC_MATVEC_ROWS * HPC_MATVEC_COLS];
static int g_hpc_matvec_x[HPC_MATVEC_COLS];
static int g_hpc_matvec_scalar_out[HPC_MATVEC_ROWS];
static int g_hpc_matvec_rvv_out[HPC_MATVEC_ROWS];
static int g_hpc_matvec_parallel_out[HPC_MATVEC_ROWS];
static struct hpc_vecadd_job g_hpc_vecadd_scalar_job;
static struct hpc_saxpy_job g_hpc_saxpy_scalar_job;
static struct hpc_stencil_job g_hpc_stencil_scalar_job;
static struct hpc_dot_job g_hpc_dot_job;
static struct hpc_matvec_job g_hpc_matvec_scalar_job;
static struct bench_series_result g_hpc_vecadd_scalar_series;
static struct bench_series_result g_hpc_saxpy_scalar_series;
static struct bench_series_result g_hpc_stencil_scalar_series;
static struct bench_series_result g_hpc_dot_scalar_series;
static struct bench_series_result g_hpc_matvec_scalar_series;
static uint64_t g_hpc_vecadd_scalar_cycles;
static uint64_t g_hpc_saxpy_scalar_cycles;
static uint64_t g_hpc_stencil_scalar_cycles;
static uint64_t g_hpc_dot_scalar_cycles;
static uint64_t g_hpc_matvec_scalar_cycles;
static int g_hpc_dot_scalar_result;
#ifdef CONFIG_RVV
static struct hpc_vecadd_job g_hpc_vecadd_rvv_job;
static struct hpc_vecadd_job g_hpc_vecadd_parallel_job;
static struct hpc_saxpy_job g_hpc_saxpy_rvv_job;
static struct hpc_saxpy_job g_hpc_saxpy_parallel_job;
static struct hpc_stencil_job g_hpc_stencil_rvv_job;
static struct hpc_stencil_job g_hpc_stencil_parallel_job;
static struct hpc_matvec_job g_hpc_matvec_rvv_job;
static struct hpc_matvec_job g_hpc_matvec_parallel_job;
static struct bench_series_result g_hpc_vecadd_rvv_series;
static struct bench_series_result g_hpc_vecadd_parallel_series;
static struct bench_series_result g_hpc_saxpy_rvv_series;
static struct bench_series_result g_hpc_saxpy_parallel_series;
static struct bench_series_result g_hpc_stencil_rvv_series;
static struct bench_series_result g_hpc_stencil_parallel_series;
static struct bench_series_result g_hpc_dot_rvv_series;
static struct bench_series_result g_hpc_dot_parallel_series;
static struct bench_series_result g_hpc_matvec_rvv_series;
static struct bench_series_result g_hpc_matvec_parallel_series;
static uint64_t g_hpc_vecadd_rvv_cycles;
static uint64_t g_hpc_vecadd_parallel_cycles;
static uint64_t g_hpc_saxpy_rvv_cycles;
static uint64_t g_hpc_saxpy_parallel_cycles;
static uint64_t g_hpc_stencil_rvv_cycles;
static uint64_t g_hpc_stencil_parallel_cycles;
static uint64_t g_hpc_dot_rvv_cycles;
static uint64_t g_hpc_dot_parallel_cycles;
static uint64_t g_hpc_matvec_rvv_cycles;
static uint64_t g_hpc_matvec_parallel_cycles;
static int g_hpc_dot_rvv_result;
static int g_hpc_dot_parallel_result;
#endif

struct rvv_probe_state {
  const char *name;
  int expected_lane0;
  volatile uint32_t iterations_done;
  volatile uint32_t failures;
};

static struct rvv_probe_state g_rvv_probe_a = {"RVV-A", 11, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_b = {"RVV-B", 13, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_c = {"RVV-C", 17, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_d = {"RVV-D", 19, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_e = {"RVV-E", 23, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_f = {"RVV-F", 29, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_g = {"RVV-G", 31, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_h = {"RVV-H", 37, 0U, 0U};
static struct rvv_probe_state g_rvv_probe_i = {"RVV-I", 41, 0U, 0U};
static volatile uint32_t g_rvv_report_emitted = 0U;

struct sched_compare_phase_result {
  const char *policy_name;
  uint32_t total_failures;
  struct hpc_stats stats;
  uint32_t task_count;
  struct hpc_task_stats task_stats[SCHED_COMPARE_MAX_TASKS];
};

struct sched_compare_phase_state {
  volatile uint32_t start_generation;
  volatile uint32_t completed_tasks;
  volatile uint32_t total_failures;
  volatile uint32_t running;
  volatile uint32_t done;
  enum sched_policy policy;
  struct sched_compare_phase_result result;
};

static void sched_compare_result_copy(
    struct sched_compare_phase_result *dst,
    const struct sched_compare_phase_result *src) {
  if (dst == NULL || src == NULL) {
    return;
  }

  dst->policy_name = src->policy_name;
  dst->total_failures = src->total_failures;
  dst->stats = src->stats;
  dst->task_count = src->task_count;
  for (uint32_t i = 0; i < src->task_count && i < SCHED_COMPARE_MAX_TASKS; i++) {
    dst->task_stats[i] = src->task_stats[i];
  }
}

struct sched_compare_task_state {
  const char *name;
  int fill_value;
  volatile uint32_t completed_generation;
};

static struct rvv_probe_state *const g_rvv_probes[] = {
    &g_rvv_probe_a, &g_rvv_probe_b, &g_rvv_probe_c, &g_rvv_probe_d,
    &g_rvv_probe_e, &g_rvv_probe_f, &g_rvv_probe_g, &g_rvv_probe_h,
    &g_rvv_probe_i,
};

static struct sched_compare_phase_state g_sched_compare_phase;
static volatile uint32_t g_sched_compare_shutdown = 0U;
static struct sched_compare_task_state g_sched_compare_tasks[] = {
    {"CMP-RVV-A", 11, 0U},
    {"CMP-RVV-B", 13, 0U},
    {"CMP-RVV-C", 17, 0U},
    {"CMP-RVV-D", 19, 0U},
    {"CMP-RVV-E", 23, 0U},
    {"CMP-RVV-F", 29, 0U},
    {"CMP-RVV-G", 31, 0U},
    {"CMP-RVV-H", 37, 0U},
    {"CMP-RVV-I", 41, 0U},
};
#endif

static const char *rvv_status(void) {
#ifdef CONFIG_RVV
  return "on";
#else
  return "off";
#endif
}

static const char *user_mode_name(enum user_mode mode) {
  if (mode == USER_MODE_SHELL) {
    return "shell";
  }
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    return "interactive";
  }
  if (mode == USER_MODE_HPC_SMOKE) {
    return "hpc-bench";
  }
  if (mode == USER_MODE_SCHED_COMPARE) {
    return "sched-compare";
  }
  return "benchmark";
}

static enum sched_policy select_sched_policy(void) {
  if (TASK_SCHED_POLICY_NAME[0] == 'v') {
    return SCHED_POLICY_VECTOR_AWARE;
  }

  return SCHED_POLICY_BASELINE;
}

static const char *selected_sched_policy_name(void) {
  return sched_policy_name(select_sched_policy());
}

static const char *user_policy_name(int policy) {
  return policy == (int)SCHED_POLICY_VECTOR_AWARE ? "vector-aware"
                                                  : "baseline";
}

static int is_legacy_user_mode(void) {
  return TASK_USER_MODE[0] == 'l' || TASK_USER_MODE[0] == 'i';
}

static int is_shell_user_mode(void) { return TASK_USER_MODE[0] == 's' && TASK_USER_MODE[1] == 'h'; }

static int is_hpc_user_mode(void) { return TASK_USER_MODE[0] == 'h'; }

static int is_sched_compare_user_mode(void) {
  return TASK_USER_MODE[0] == 's' && TASK_USER_MODE[1] == 'c';
}

static enum user_mode select_user_mode(void) {
  if (is_shell_user_mode()) {
    return USER_MODE_SHELL;
  }
  if (is_legacy_user_mode()) {
    return USER_MODE_LEGACY_INTERACTIVE;
  }
  if (is_hpc_user_mode()) {
    return USER_MODE_HPC_SMOKE;
  }
  if (is_sched_compare_user_mode()) {
    return USER_MODE_SCHED_COMPARE;
  }

  return USER_MODE_BENCHMARK;
}

static void emit_ready_banner(enum user_mode mode) {
  kprintf("firstos-rvv ready profile=%s harts=%d rvv=%s mode=%s policy=%s\n",
          TASK_PROFILE_NAME, (int)PLATFORM_ACTIVE_HARTS, rvv_status(),
          user_mode_name(mode), selected_sched_policy_name());
}

// 用户任务不能直接调用内核 panic；一旦 benchmark 自检失败，在用户态打印
// 失败原因后停在原地，避免再执行 supervisor-only CSR 路径。
#ifdef CONFIG_RVV
__attribute__((__noreturn__)) static void user_fail(const char *message) {
  printf("user-fail: %s\n", message != NULL ? message : "unknown");
  while (1) {
    task_delay(TASK_REPORT_INTERVAL);
  }
}
#endif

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

    if (!denied_reported && read(0, &ignored, 1U) < 0) {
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

static void start_benchmark_tasks(void) {
  create_task_or_panic(task_l1_a, TASK_LOW_PRIORITY, 0U);
  create_task_or_panic(task_l2_a, TASK_MID_PRIORITY, 0U);
  create_task_or_panic(task_l4_a, TASK_HIGH_PRIORITY, 0U);
#ifdef CONFIG_RVV
  // 让 RVV 任务数超过可用 hart，强制同一 hart 发生 vector task 轮转；
  // 否则 corruption 模式下也可能因为任务长期占住各自 hart 而“假通过”。
  create_task_or_panic(task_rvv_a, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_b, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_c, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_d, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_e, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_f, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_g, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_h, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_i, RVV_TEST_PRIORITY, TASK_FLAG_VECTOR);
  create_task_or_panic(task_rvv_reporter, TASK_HIGH_PRIORITY, 0U);
#endif
}

#ifdef CONFIG_RVV
static void start_sched_compare_flow(void);
#endif

static void arm_demo_timers(void) {
  g_alarm_periodic_3.handle = create_alarm_or_panic(&g_alarm_periodic_3);
  g_alarm_oneshot_5.handle = create_alarm_or_panic(&g_alarm_oneshot_5);
  g_alarm_oneshot_7.handle = create_alarm_or_panic(&g_alarm_oneshot_7);
}

static void start_benchmark_first_flow(void) {
  arm_demo_timers();
  start_benchmark_tasks();
}

static void start_shell_flow(void) {
  create_task_or_panic(task_shell, TASK_CMD_PRIORITY, TASK_FLAG_FOREGROUND);
}

static void start_legacy_interactive_flow(void) {
  start_shell_flow();
}

static int str_eq(const char *lhs, const char *rhs) {
  int i = 0;

  if (lhs == NULL || rhs == NULL) {
    return 0;
  }
  while (lhs[i] != '\0' && rhs[i] != '\0') {
    if (lhs[i] != rhs[i]) {
      return 0;
    }
    i++;
  }
  return lhs[i] == rhs[i];
}

static int str_len(const char *s) {
  int len = 0;

  if (s == NULL) {
    return 0;
  }
  while (s[len] != '\0') {
    len++;
  }
  return len;
}

static int parse_int(const char *s) {
  int sign = 1;
  int value = 0;
  int i = 0;

  if (s == NULL) {
    return 0;
  }
  if (s[0] == '-') {
    sign = -1;
    i++;
  } else if (s[0] == '+') {
    i++;
  }
  while (s[i] >= '0' && s[i] <= '9') {
    value = value * 10 + (int)(s[i] - '0');
    i++;
  }
  return value * sign;
}

static int parse_words(char *line, char *argv[], int max_args) {
  int argc = 0;
  int i = 0;

  while (line != NULL && line[i] != '\0' && argc < max_args) {
    while (line[i] == ' ' || line[i] == '\t') {
      i++;
    }
    if (line[i] == '\0') {
      break;
    }
    argv[argc++] = &line[i];
    while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t') {
      i++;
    }
    if (line[i] == '\0') {
      break;
    }
    line[i++] = '\0';
  }

  return argc;
}

static void print_prompt(void) { printf("musepi$ "); }

static void shell_cmd_help(void) {
  puts("help ps run wait kill exit ls cd pwd cat write touch rm mkdir clear stats policy bench hpc schedcmp");
}

static void shell_cmd_ps(void) {
  struct proc_info infos[MAX_TASKS];
  int count = ps(infos, MAX_TASKS);

  if (count < 0) {
    puts("ps failed");
    return;
  }
  puts("pid ppid state name");
  for (int i = 0; i < count; i++) {
    printf("%d %d %d %s\n", infos[i].pid, infos[i].ppid, infos[i].state,
           infos[i].name);
  }
}

static void shell_cmd_pwd(void) {
  char cwd[MEMFS_PATH_MAX];

  if (getcwd(cwd, sizeof(cwd)) != 0) {
    puts("pwd failed");
    return;
  }
  puts(cwd);
}

static void shell_cmd_ls(const char *path) {
  int fd;
  struct dirent ent;
  const char *target = path != NULL ? path : ".";

  fd = open(target, O_RDONLY);
  if (fd < 0) {
    puts("ls failed");
    return;
  }
  while (readdir(fd, &ent) > 0) {
    printf("%s%s\n", ent.name, ent.type == MEMFS_TYPE_DIR ? "/" : "");
  }
  (void)close(fd);
}

static void shell_cmd_cat(const char *path) {
  int fd;
  char buf[64];
  int n;

  if (path == NULL) {
    puts("cat: missing file");
    return;
  }
  fd = open(path, O_RDONLY);
  if (fd < 0) {
    puts("cat failed");
    return;
  }
  while ((n = read(fd, buf, sizeof(buf))) > 0) {
    (void)write(1, buf, (unsigned int)n);
  }
  (void)close(fd);
  if (n >= 0) {
    (void)write(1, "\n", 1U);
  }
}

static void shell_cmd_write(const char *path, int argc, char *argv[]) {
  int fd;

  if (path == NULL) {
    puts("write: missing file");
    return;
  }
  fd = open(path, O_CREATE | O_TRUNC | O_WRONLY);
  if (fd < 0) {
    puts("write failed");
    return;
  }
  for (int i = 0; i < argc; i++) {
    if (i != 0) {
      (void)write(fd, " ", 1U);
    }
    (void)write(fd, argv[i], (unsigned int)str_len(argv[i]));
  }
  (void)close(fd);
}

static void shell_cmd_run_program(const char *prog, int argc, char *argv[]) {
  int pid;

  if (prog == NULL) {
    puts("run: missing program");
    return;
  }
  pid = spawn(prog, argc, (const char *const *)argv);
  if (pid < 0) {
    puts("spawn failed");
    return;
  }
  printf("pid=%d\n", pid);
}

static void task_shell(void) {
  char line[128];
  char *argv[PROC_MAX_ARGS];

  (void)proc_register_current("shell", TASK_FLAG_FOREGROUND);
  puts("MusePi shell ready");
  while (1) {
    int argc;

    print_prompt();
    if (read_line(line, sizeof(line)) < 0) {
      puts("read error");
      continue;
    }
    argc = parse_words(line, argv, PROC_MAX_ARGS);
    if (argc == 0) {
      continue;
    }

    if (str_eq(argv[0], "help")) {
      shell_cmd_help();
    } else if (str_eq(argv[0], "ps")) {
      shell_cmd_ps();
    } else if (str_eq(argv[0], "pwd")) {
      shell_cmd_pwd();
    } else if (str_eq(argv[0], "ls")) {
      shell_cmd_ls(argc > 1 ? argv[1] : NULL);
    } else if (str_eq(argv[0], "cd")) {
      if (argc < 2 || chdir(argv[1]) != 0) {
        puts("cd failed");
      }
    } else if (str_eq(argv[0], "mkdir")) {
      if (argc < 2 || mkdir(argv[1]) != 0) {
        puts("mkdir failed");
      }
    } else if (str_eq(argv[0], "rm")) {
      if (argc < 2 || unlink(argv[1]) != 0) {
        puts("rm failed");
      }
    } else if (str_eq(argv[0], "touch")) {
      int fd = argc < 2 ? -1 : open(argv[1], O_CREATE | O_WRONLY);
      if (fd < 0) {
        puts("touch failed");
      } else {
        (void)close(fd);
      }
    } else if (str_eq(argv[0], "cat")) {
      shell_cmd_cat(argc > 1 ? argv[1] : NULL);
    } else if (str_eq(argv[0], "write")) {
      shell_cmd_write(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                      argc > 2 ? &argv[2] : NULL);
    } else if (str_eq(argv[0], "clear")) {
      (void)write(1, "\033[2J\033[H", 7U);
    } else if (str_eq(argv[0], "stats")) {
      if (argc > 1 && str_eq(argv[1], "reset")) {
        (void)stats_reset();
      } else {
        (void)stats_dump();
      }
    } else if (str_eq(argv[0], "policy")) {
      if (argc > 1) {
        (void)hpc_set_policy(str_eq(argv[1], "vector-aware")
                                 ? (int)SCHED_POLICY_VECTOR_AWARE
                                 : (int)SCHED_POLICY_BASELINE);
      }
      printf("policy=%s\n", user_policy_name(hpc_get_policy()));
    } else if (str_eq(argv[0], "run")) {
      shell_cmd_run_program(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                            argc > 2 ? &argv[2] : NULL);
    } else if (str_eq(argv[0], "wait")) {
      int status = 0;
      int target = argc > 1 ? parse_int(argv[1]) : -1;
      int pid = waitpid(target, &status);

      if (pid < 0) {
        puts("wait failed");
      } else {
        printf("wait pid=%d status=%d\n", pid, status);
      }
    } else if (str_eq(argv[0], "kill")) {
      if (argc < 2 || kill(parse_int(argv[1])) != 0) {
        puts("kill failed");
      }
    } else if (str_eq(argv[0], "bench")) {
      shell_cmd_run_program("bench", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (str_eq(argv[0], "hpc")) {
      shell_cmd_run_program("hpc", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (str_eq(argv[0], "schedcmp")) {
      shell_cmd_run_program("schedcmp", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (str_eq(argv[0], "exit")) {
      puts("pid 1 cannot exit");
    } else {
      puts("unknown command");
    }
  }
}

int user_spawn_builtin_program(const char *prog, int argc,
                               const char *const argv[]) {
  int parent_pid = proc_current_pid();
  const char *name = prog;

  if (prog == NULL) {
    return -1;
  }
  if (prog[0] == '/') {
    const char *scan = prog;
    const char *last = prog;

    while (*scan != '\0') {
      if (*scan == '/') {
        last = scan + 1;
      }
      scan++;
    }
    name = last;
  }

#ifdef CONFIG_RVV
  if (str_eq(name, "hpc")) {
    return proc_spawn(task_prog_hpc, "hpc", HPC_LAUNCHER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "schedcmp")) {
    return proc_spawn(task_prog_schedcmp, "schedcmp", TASK_HIGH_PRIORITY, 0U,
                      parent_pid, argc, argv);
  }
  if (str_eq(name, "_hpcw0")) {
    return proc_spawn(task_hpc_worker_0, "_hpcw0", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw1")) {
    return proc_spawn(task_hpc_worker_1, "_hpcw1", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw2")) {
    return proc_spawn(task_hpc_worker_2, "_hpcw2", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw3")) {
    return proc_spawn(task_hpc_worker_3, "_hpcw3", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw4")) {
    return proc_spawn(task_hpc_worker_4, "_hpcw4", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw5")) {
    return proc_spawn(task_hpc_worker_5, "_hpcw5", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw6")) {
    return proc_spawn(task_hpc_worker_6, "_hpcw6", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_hpcw7")) {
    return proc_spawn(task_hpc_worker_7, "_hpcw7", HPC_WORKER_PRIORITY,
                      TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, parent_pid,
                      argc, argv);
  }
  if (str_eq(name, "_cmprvva")) {
    return proc_spawn(task_sched_compare_rvv_a, "_cmprvva", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvb")) {
    return proc_spawn(task_sched_compare_rvv_b, "_cmprvvb", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvc")) {
    return proc_spawn(task_sched_compare_rvv_c, "_cmprvvc", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvd")) {
    return proc_spawn(task_sched_compare_rvv_d, "_cmprvvd", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvve")) {
    return proc_spawn(task_sched_compare_rvv_e, "_cmprvve", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvf")) {
    return proc_spawn(task_sched_compare_rvv_f, "_cmprvvf", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvg")) {
    return proc_spawn(task_sched_compare_rvv_g, "_cmprvvg", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvh")) {
    return proc_spawn(task_sched_compare_rvv_h, "_cmprvvh", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmprvvi")) {
    return proc_spawn(task_sched_compare_rvv_i, "_cmprvvi", RVV_TEST_PRIORITY,
                      TASK_FLAG_VECTOR, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmpl1")) {
    return proc_spawn(task_sched_compare_scalar_l1, "_cmpl1", RVV_TEST_PRIORITY,
                      0U, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmpl2")) {
    return proc_spawn(task_sched_compare_scalar_l2, "_cmpl2", RVV_TEST_PRIORITY,
                      0U, parent_pid, argc, argv);
  }
  if (str_eq(name, "_cmpl4")) {
    return proc_spawn(task_sched_compare_scalar_l4, "_cmpl4", RVV_TEST_PRIORITY,
                      0U, parent_pid, argc, argv);
  }
#endif
  return -1;
}

static int spawn_internal_program(const char *prog) {
  char path[MEMFS_PATH_MAX];
  int pos = 0;

  if (prog == NULL) {
    return -1;
  }
  if (prog[0] == '/') {
    return spawn(prog, 0, NULL);
  }
  if (prog[0] == '_') {
    static const char prefix[] = "/.sys/";

    for (int i = 0; prefix[i] != '\0' && pos + 1 < MEMFS_PATH_MAX; i++) {
      path[pos++] = prefix[i];
    }
  } else {
    static const char prefix[] = "/bin/";

    for (int i = 0; prefix[i] != '\0' && pos + 1 < MEMFS_PATH_MAX; i++) {
      path[pos++] = prefix[i];
    }
  }
  for (int i = 0; prog[i] != '\0' && pos + 1 < MEMFS_PATH_MAX; i++) {
    path[pos++] = prog[i];
  }
  path[pos] = '\0';
  return spawn(path, 0, NULL);
}

#ifdef CONFIG_RVV
static void hpc_smoke_kernel(int worker_id, int begin, int end, void *arg) {
  struct hpc_smoke_state *state = (struct hpc_smoke_state *)arg;

  if (state == NULL) {
    return;
  }

  for (int i = begin; i < end; i++) {
    state->touched[i] = (uint32_t)(i + 1);
  }
  __sync_fetch_and_add(&state->chunks_completed, 1U);

  if (worker_id >= 0 && worker_id < HPC_SMOKE_WORKERS &&
      state->worker_seen[worker_id] == 0U) {
    state->worker_seen[worker_id] = 1U;
    __sync_fetch_and_add(&state->participating_workers, 1U);
  }
}

static void hpc_smoke_reset(struct hpc_smoke_state *state) {
  if (state == NULL) {
    return;
  }

  for (int i = 0; i < HPC_SMOKE_LENGTH; i++) {
    state->touched[i] = 0U;
  }
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    state->worker_seen[i] = 0U;
  }
  state->chunks_completed = 0U;
  state->participating_workers = 0U;
}

static void hpc_smoke_validate_or_panic(const struct hpc_smoke_state *state) {
  int expected_chunks;

  if (state == NULL) {
    user_fail("hpc smoke state null");
  }

  for (int i = 0; i < HPC_SMOKE_LENGTH; i++) {
    if (state->touched[i] != (uint32_t)(i + 1)) {
      user_fail("hpc smoke validation failed");
    }
  }

  expected_chunks = (HPC_SMOKE_LENGTH + HPC_SMOKE_GRAIN - 1) / HPC_SMOKE_GRAIN;
  if ((int)state->chunks_completed != expected_chunks) {
    user_fail("hpc smoke chunk accounting failed");
  }
}

static void hpc_vecadd_prepare_inputs(void) {
  for (int i = 0; i < HPC_VECADD_LENGTH; i++) {
    g_hpc_vecadd_a[i] = i * 3 + 1;
    g_hpc_vecadd_b[i] = i * 5 + 7;
    g_hpc_vecadd_scalar_out[i] = 0;
    g_hpc_vecadd_rvv_out[i] = 0;
    g_hpc_vecadd_parallel_out[i] = 0;
  }
}

static void hpc_saxpy_prepare_inputs(void) {
  for (int i = 0; i < HPC_SAXPY_LENGTH; i++) {
    g_hpc_saxpy_x[i] = (i % 29) - 14;
    g_hpc_saxpy_y[i] = i * 2 + 3;
    g_hpc_saxpy_scalar_out[i] = 0;
    g_hpc_saxpy_rvv_out[i] = 0;
    g_hpc_saxpy_parallel_out[i] = 0;
  }
}

static void hpc_stencil_prepare_inputs(void) {
  for (int i = 0; i < HPC_STENCIL_LENGTH; i++) {
    g_hpc_stencil_in[i] = (i % 31) - 15;
    g_hpc_stencil_scalar_out[i] = 0;
    g_hpc_stencil_rvv_out[i] = 0;
    g_hpc_stencil_parallel_out[i] = 0;
  }
}

static void hpc_dot_prepare_inputs(void) {
  for (int i = 0; i < HPC_DOT_LENGTH; i++) {
    g_hpc_dot_a[i] = (i % 19) - 9;
    g_hpc_dot_b[i] = (i % 23) - 11;
  }
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    g_hpc_dot_partials[i] = 0;
  }
}

static void hpc_matvec_prepare_inputs(void) {
  for (int row = 0; row < HPC_MATVEC_ROWS; row++) {
    g_hpc_matvec_scalar_out[row] = 0;
    g_hpc_matvec_rvv_out[row] = 0;
    g_hpc_matvec_parallel_out[row] = 0;
    for (int col = 0; col < HPC_MATVEC_COLS; col++) {
      g_hpc_matvec_matrix[row * HPC_MATVEC_COLS + col] =
          ((row * 7 + col * 3) % 17) - 8;
    }
  }

  for (int col = 0; col < HPC_MATVEC_COLS; col++) {
    g_hpc_matvec_x[col] = ((col * 5) % 19) - 9;
  }
}

static void vecadd_scalar_kernel_range(int worker_id, int begin, int end,
                                       void *arg) {
  struct hpc_vecadd_job *job = (struct hpc_vecadd_job *)arg;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  for (int i = begin; i < end; i++) {
    job->dst[i] = job->lhs[i] + job->rhs[i];
  }
}

static void saxpy_scalar_kernel_range(int worker_id, int begin, int end,
                                      void *arg) {
  struct hpc_saxpy_job *job = (struct hpc_saxpy_job *)arg;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  for (int i = begin; i < end; i++) {
    job->dst[i] = job->alpha * job->x[i] + job->y[i];
  }
}

static void stencil_scalar_kernel_range(int worker_id, int begin, int end,
                                        void *arg) {
  struct hpc_stencil_job *job = (struct hpc_stencil_job *)arg;
  int index = begin;
  int limit = end;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  if (index == 0) {
    job->dst[0] = job->src[0];
    index = 1;
  }
  if (limit == HPC_STENCIL_LENGTH) {
    job->dst[HPC_STENCIL_LENGTH - 1] = job->src[HPC_STENCIL_LENGTH - 1];
    limit = HPC_STENCIL_LENGTH - 1;
  }

  for (int i = index; i < limit; i++) {
    job->dst[i] = job->src[i - 1] + job->src[i] + job->src[i + 1];
  }
}

static void hpc_validate_i32_array_or_panic(const int *actual,
                                            const int *expected, int length,
                                            const char *message) {
  if (actual == NULL || expected == NULL) {
    user_fail(message);
  }

  for (int i = 0; i < length; i++) {
    if (actual[i] != expected[i]) {
      user_fail(message);
    }
  }
}

static int dot_scalar_kernel_range(int worker_id, int begin, int end,
                                   void *arg) {
  struct hpc_dot_job *job = (struct hpc_dot_job *)arg;
  int sum = 0;

  (void)worker_id;
  if (job == NULL) {
    return 0;
  }

  for (int i = begin; i < end; i++) {
    sum += job->lhs[i] * job->rhs[i];
  }

  return sum;
}

static int dot_scalar_run(struct hpc_dot_job *job) {
  return dot_scalar_kernel_range(-1, 0, HPC_DOT_LENGTH, (void *)job);
}

static void matvec_scalar_kernel_range(int worker_id, int begin, int end,
                                       void *arg) {
  struct hpc_matvec_job *job = (struct hpc_matvec_job *)arg;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  for (int row = begin; row < end; row++) {
    const int *row_ptr = job->matrix + row * job->cols;
    int sum = 0;

    for (int col = 0; col < job->cols; col++) {
      sum += row_ptr[col] * job->vec[col];
    }
    job->dst[row] = sum;
  }
}

static void dot_partial_kernel(int worker_id, int begin, int end, void *arg) {
  struct hpc_dot_job *job = (struct hpc_dot_job *)arg;
  int partial;

  if (job == NULL || job->partials == NULL) {
    return;
  }

  if (worker_id < 0 || worker_id >= HPC_SMOKE_WORKERS) {
    return;
  }

#ifdef CONFIG_RVV
  partial = dot_rvv_kernel_range(worker_id, begin, end, arg);
#else
  partial = dot_scalar_kernel_range(worker_id, begin, end, arg);
#endif
  job->partials[worker_id] += partial;
}

static void hpc_dot_validate_or_panic(int actual, int expected,
                                      const char *variant) {
  if (actual != expected) {
    (void)variant;
    user_fail("dot validation failed");
  }
}

static void hpc_emit_kernel_result(const char *kernel, const char *variant,
                                   uint64_t cycles,
                                   const struct hpc_stats *stats) {
  if (stats == NULL) {
    return;
  }

  user_emit_benchmark_contract_line(
      kernel, variant, cycles, stats->total_context_switches,
      stats->total_vector_saves, stats->total_vector_restores,
      stats->scheduler_cycles, "ok");
}

static void hpc_bench_init_jobs(void) {
  g_hpc_vecadd_scalar_job.dst = g_hpc_vecadd_scalar_out;
  g_hpc_vecadd_scalar_job.lhs = g_hpc_vecadd_a;
  g_hpc_vecadd_scalar_job.rhs = g_hpc_vecadd_b;
  g_hpc_saxpy_scalar_job.dst = g_hpc_saxpy_scalar_out;
  g_hpc_saxpy_scalar_job.x = g_hpc_saxpy_x;
  g_hpc_saxpy_scalar_job.y = g_hpc_saxpy_y;
  g_hpc_saxpy_scalar_job.alpha = HPC_SAXPY_ALPHA;
  g_hpc_stencil_scalar_job.dst = g_hpc_stencil_scalar_out;
  g_hpc_stencil_scalar_job.src = g_hpc_stencil_in;
  g_hpc_dot_job.lhs = g_hpc_dot_a;
  g_hpc_dot_job.rhs = g_hpc_dot_b;
  g_hpc_dot_job.partials = g_hpc_dot_partials;
  g_hpc_matvec_scalar_job.dst = g_hpc_matvec_scalar_out;
  g_hpc_matvec_scalar_job.matrix = g_hpc_matvec_matrix;
  g_hpc_matvec_scalar_job.vec = g_hpc_matvec_x;
  g_hpc_matvec_scalar_job.cols = HPC_MATVEC_COLS;
#ifdef CONFIG_RVV
  g_hpc_vecadd_rvv_job.dst = g_hpc_vecadd_rvv_out;
  g_hpc_vecadd_rvv_job.lhs = g_hpc_vecadd_a;
  g_hpc_vecadd_rvv_job.rhs = g_hpc_vecadd_b;
  g_hpc_vecadd_parallel_job.dst = g_hpc_vecadd_parallel_out;
  g_hpc_vecadd_parallel_job.lhs = g_hpc_vecadd_a;
  g_hpc_vecadd_parallel_job.rhs = g_hpc_vecadd_b;
  g_hpc_saxpy_rvv_job.dst = g_hpc_saxpy_rvv_out;
  g_hpc_saxpy_rvv_job.x = g_hpc_saxpy_x;
  g_hpc_saxpy_rvv_job.y = g_hpc_saxpy_y;
  g_hpc_saxpy_rvv_job.alpha = HPC_SAXPY_ALPHA;
  g_hpc_saxpy_parallel_job.dst = g_hpc_saxpy_parallel_out;
  g_hpc_saxpy_parallel_job.x = g_hpc_saxpy_x;
  g_hpc_saxpy_parallel_job.y = g_hpc_saxpy_y;
  g_hpc_saxpy_parallel_job.alpha = HPC_SAXPY_ALPHA;
  g_hpc_stencil_rvv_job.dst = g_hpc_stencil_rvv_out;
  g_hpc_stencil_rvv_job.src = g_hpc_stencil_in;
  g_hpc_stencil_parallel_job.dst = g_hpc_stencil_parallel_out;
  g_hpc_stencil_parallel_job.src = g_hpc_stencil_in;
  g_hpc_matvec_rvv_job.dst = g_hpc_matvec_rvv_out;
  g_hpc_matvec_rvv_job.matrix = g_hpc_matvec_matrix;
  g_hpc_matvec_rvv_job.vec = g_hpc_matvec_x;
  g_hpc_matvec_rvv_job.cols = HPC_MATVEC_COLS;
  g_hpc_matvec_parallel_job.dst = g_hpc_matvec_parallel_out;
  g_hpc_matvec_parallel_job.matrix = g_hpc_matvec_matrix;
  g_hpc_matvec_parallel_job.vec = g_hpc_matvec_x;
  g_hpc_matvec_parallel_job.cols = HPC_MATVEC_COLS;
#endif
}

static int hpc_bench_no_prepare(void *arg) {
  (void)arg;
  return 0;
}

static int hpc_bench_no_validate(void *arg) {
  (void)arg;
  return 0;
}

static int hpc_bench_prepare_vecadd(void *arg) {
  (void)arg;
  hpc_vecadd_prepare_inputs();
  return 0;
}

static int hpc_bench_run_vecadd_scalar(void *arg) {
  (void)arg;
  vecadd_scalar_kernel_range(0, 0, HPC_VECADD_LENGTH, &g_hpc_vecadd_scalar_job);
  return 0;
}

#ifdef CONFIG_RVV
static int hpc_bench_run_vecadd_rvv(void *arg) {
  (void)arg;
  vecadd_rvv_kernel_range(0, 0, HPC_VECADD_LENGTH, &g_hpc_vecadd_rvv_job);
  return 0;
}

static int hpc_bench_run_vecadd_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_VECADD_LENGTH, HPC_VECADD_GRAIN,
                       vecadd_rvv_kernel_range, &g_hpc_vecadd_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_vecadd_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_vecadd_rvv_out, g_hpc_vecadd_scalar_out,
                                  HPC_VECADD_LENGTH,
                                  "vecadd validation failed");
  return 0;
}

static int hpc_bench_validate_vecadd_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_vecadd_parallel_out,
                                  g_hpc_vecadd_scalar_out, HPC_VECADD_LENGTH,
                                  "vecadd validation failed");
  return 0;
}
#endif

static int hpc_bench_prepare_saxpy(void *arg) {
  (void)arg;
  hpc_saxpy_prepare_inputs();
  return 0;
}

static int hpc_bench_run_saxpy_scalar(void *arg) {
  (void)arg;
  saxpy_scalar_kernel_range(0, 0, HPC_SAXPY_LENGTH, &g_hpc_saxpy_scalar_job);
  return 0;
}

#ifdef CONFIG_RVV
static int hpc_bench_run_saxpy_rvv(void *arg) {
  (void)arg;
  saxpy_rvv_kernel_range(0, 0, HPC_SAXPY_LENGTH, &g_hpc_saxpy_rvv_job);
  return 0;
}

static int hpc_bench_run_saxpy_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_SAXPY_LENGTH, HPC_SAXPY_GRAIN,
                       saxpy_rvv_kernel_range, &g_hpc_saxpy_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_saxpy_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_saxpy_rvv_out, g_hpc_saxpy_scalar_out,
                                  HPC_SAXPY_LENGTH, "saxpy validation failed");
  return 0;
}

static int hpc_bench_validate_saxpy_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_saxpy_parallel_out,
                                  g_hpc_saxpy_scalar_out, HPC_SAXPY_LENGTH,
                                  "saxpy validation failed");
  return 0;
}
#endif

static int hpc_bench_prepare_stencil(void *arg) {
  (void)arg;
  hpc_stencil_prepare_inputs();
  return 0;
}

static int hpc_bench_run_stencil_scalar(void *arg) {
  (void)arg;
  stencil_scalar_kernel_range(0, 0, HPC_STENCIL_LENGTH,
                              &g_hpc_stencil_scalar_job);
  return 0;
}

#ifdef CONFIG_RVV
static int hpc_bench_run_stencil_rvv(void *arg) {
  (void)arg;
  stencil_rvv_kernel_range(0, 0, HPC_STENCIL_LENGTH, &g_hpc_stencil_rvv_job);
  return 0;
}

static int hpc_bench_run_stencil_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_STENCIL_LENGTH, HPC_STENCIL_GRAIN,
                       stencil_rvv_kernel_range,
                       &g_hpc_stencil_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_stencil_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_stencil_rvv_out,
                                  g_hpc_stencil_scalar_out,
                                  HPC_STENCIL_LENGTH,
                                  "stencil validation failed");
  return 0;
}

static int hpc_bench_validate_stencil_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_stencil_parallel_out,
                                  g_hpc_stencil_scalar_out,
                                  HPC_STENCIL_LENGTH,
                                  "stencil validation failed");
  return 0;
}
#endif

static int hpc_bench_prepare_dot(void *arg) {
  (void)arg;
  hpc_dot_prepare_inputs();
  return 0;
}

static int hpc_bench_run_dot_scalar(void *arg) {
  (void)arg;
  g_hpc_dot_scalar_result = dot_scalar_run(&g_hpc_dot_job);
  return 0;
}

#ifdef CONFIG_RVV
static int hpc_bench_run_dot_rvv(void *arg) {
  (void)arg;
  g_hpc_dot_rvv_result = dot_rvv_kernel_range(0, 0, HPC_DOT_LENGTH, &g_hpc_dot_job);
  return 0;
}

static int hpc_bench_run_dot_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_DOT_LENGTH, HPC_DOT_GRAIN, dot_partial_kernel,
                       &g_hpc_dot_job) != 0) {
    return -1;
  }
  if (hpc_barrier() != 0) {
    return -1;
  }
  return hpc_reduce_sum_i32(g_hpc_dot_partials, hpc_runtime_worker_count(),
                            &g_hpc_dot_parallel_result);
}

static int hpc_bench_validate_dot_rvv(void *arg) {
  (void)arg;
  hpc_dot_validate_or_panic(g_hpc_dot_rvv_result, g_hpc_dot_scalar_result, "rvv");
  return 0;
}

static int hpc_bench_validate_dot_parallel(void *arg) {
  (void)arg;
  hpc_dot_validate_or_panic(g_hpc_dot_parallel_result, g_hpc_dot_scalar_result,
                            "parallel-rvv");
  return 0;
}
#endif

static int hpc_bench_prepare_matvec(void *arg) {
  (void)arg;
  hpc_matvec_prepare_inputs();
  return 0;
}

static int hpc_bench_run_matvec_scalar(void *arg) {
  (void)arg;
  matvec_scalar_kernel_range(0, 0, HPC_MATVEC_ROWS, &g_hpc_matvec_scalar_job);
  return 0;
}

#ifdef CONFIG_RVV
static int hpc_bench_run_matvec_rvv(void *arg) {
  (void)arg;
  matvec_rvv_kernel_range(0, 0, HPC_MATVEC_ROWS, &g_hpc_matvec_rvv_job);
  return 0;
}

static int hpc_bench_run_matvec_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_MATVEC_ROWS, HPC_MATVEC_GRAIN,
                       matvec_rvv_kernel_range,
                       &g_hpc_matvec_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_matvec_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_matvec_rvv_out,
                                  g_hpc_matvec_scalar_out, HPC_MATVEC_ROWS,
                                  "matvec validation failed");
  return 0;
}

static int hpc_bench_validate_matvec_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array_or_panic(g_hpc_matvec_parallel_out,
                                  g_hpc_matvec_scalar_out, HPC_MATVEC_ROWS,
                                  "matvec validation failed");
  return 0;
}
#endif

static void sched_compare_emit_phase_result(const char *policy_name,
                                            uint64_t cycles,
                                            const struct hpc_stats *stats,
                                            uint32_t failures) {
  const char *name =
      (policy_name == NULL) ? "unknown-policy" : policy_name;

  if (stats == NULL) {
    return;
  }

  printf("sched-compare-phase policy=%s cycles=%ld vector_switches=%d vector_mixed_switches=%d vector_affinity_hits=%d context_switches=%d scheduler_cycles=%ld failures=%d result=%s\n",
         name, (long)cycles, (int)stats->vector_switches,
         (int)stats->vector_mixed_switches, (int)stats->vector_affinity_hits,
         (int)stats->total_context_switches, (long)stats->scheduler_cycles,
         (int)failures,
         failures == 0U ? "ok" : "fail");

  user_emit_benchmark_contract_line(
      "sched-compare", name, cycles, stats->total_context_switches,
      stats->total_vector_saves, stats->total_vector_restores,
      stats->scheduler_cycles, failures == 0U ? "ok" : "fail");
}

static void sched_compare_emit_summary(
    const struct sched_compare_phase_result *baseline,
    const struct sched_compare_phase_result *vector_aware) {
  if (baseline == NULL || vector_aware == NULL) {
    return;
  }

  printf("sched-compare-summary baseline_mixed=%d vector_aware_mixed=%d baseline_switches=%d vector_aware_switches=%d baseline_affinity_hits=%d vector_aware_affinity_hits=%d baseline_sched_cycles=%ld vector_aware_sched_cycles=%ld result=ok\n",
         (int)baseline->stats.vector_mixed_switches,
         (int)vector_aware->stats.vector_mixed_switches,
         (int)baseline->stats.vector_switches,
         (int)vector_aware->stats.vector_switches,
         (int)baseline->stats.vector_affinity_hits,
         (int)vector_aware->stats.vector_affinity_hits,
         (long)baseline->stats.scheduler_cycles,
         (long)vector_aware->stats.scheduler_cycles);
}

static void capture_sched_compare_task_stats_or_panic(
    struct sched_compare_phase_result *result) {
  uint32_t count = 0U;

  if (result == NULL) {
    user_fail("sched compare result null");
  }

  for (int task_id = 0; task_id < SCHED_COMPARE_MAX_TASKS; task_id++) {
    if (hpc_get_task_stats(task_id, &result->task_stats[count]) != 0) {
      break;
    }
    count++;
  }
  result->task_count = count;
}

static void emit_sched_compare_task_stats(
    const struct sched_compare_phase_result *result) {
  if (result == NULL) {
    return;
  }

  for (uint32_t i = 0; i < result->task_count; i++) {
    user_emit_task_stats_line(result->policy_name, &result->task_stats[i]);
  }
}

static void start_hpc_smoke_flow(void) {
  static task_entry_t const worker_entries[] = {
      task_hpc_worker_0, task_hpc_worker_1, task_hpc_worker_2, task_hpc_worker_3,
      task_hpc_worker_4, task_hpc_worker_5, task_hpc_worker_6, task_hpc_worker_7,
  };

  if (hpc_runtime_set_worker_count(HPC_SMOKE_WORKERS) != 0) {
    panic("hpc worker count");
  }
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    create_task_or_panic(worker_entries[i], HPC_WORKER_PRIORITY,
                         TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR);
  }
  create_task_or_panic(task_hpc_launcher, HPC_LAUNCHER_PRIORITY,
                       TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR);
}
#endif

static enum user_mode normalize_user_mode(enum user_mode mode) {
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    return USER_MODE_SHELL;
  }
#ifndef CONFIG_RVV
  if (mode == USER_MODE_HPC_SMOKE || mode == USER_MODE_SCHED_COMPARE) {
    return USER_MODE_BENCHMARK;
  }
#endif
  return mode;
}

static void start_selected_user_mode(enum user_mode mode) {
  if (mode == USER_MODE_SHELL) {
    start_shell_flow();
    return;
  }
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    start_legacy_interactive_flow();
    return;
  }
#ifdef CONFIG_RVV
  if (mode == USER_MODE_HPC_SMOKE) {
    start_hpc_smoke_flow();
    return;
  }
  if (mode == USER_MODE_SCHED_COMPARE) {
    start_sched_compare_flow();
    return;
  }
#endif

  start_benchmark_first_flow();
}

static void emit_mode_armed(enum user_mode mode) {
  if (mode == USER_MODE_SHELL) {
    kprintf("shell armed profile=%s mode=shell prompt=on memfs=on\n",
            TASK_PROFILE_NAME);
    return;
  }
  if (mode == USER_MODE_LEGACY_INTERACTIVE) {
    kprintf("legacy demo armed profile=%s mode=interactive tasks=4 prompt=on\n",
            TASK_PROFILE_NAME);
    return;
  }
#ifdef CONFIG_RVV
  if (mode == USER_MODE_HPC_SMOKE) {
    kprintf("hpc bench armed profile=%s mode=hpc workers=%d worker_prio=%d launcher_prio=%d timers=off smoke_length=%d vecadd_n=%d vecadd_grain=%d saxpy_n=%d saxpy_grain=%d saxpy_alpha=%d stencil_n=%d stencil_grain=%d dot_n=%d dot_grain=%d\n",
            TASK_PROFILE_NAME, HPC_SMOKE_WORKERS, HPC_WORKER_PRIORITY,
            HPC_LAUNCHER_PRIORITY, HPC_SMOKE_LENGTH, HPC_VECADD_LENGTH,
            HPC_VECADD_GRAIN, HPC_SAXPY_LENGTH, HPC_SAXPY_GRAIN,
            HPC_SAXPY_ALPHA, HPC_STENCIL_LENGTH, HPC_STENCIL_GRAIN,
            HPC_DOT_LENGTH, HPC_DOT_GRAIN);
    return;
  }
  if (mode == USER_MODE_SCHED_COMPARE) {
    kprintf("sched compare armed profile=%s mode=sched-compare vector_tasks=%d scalar_tasks=%d phases=%d timers=off\n",
            TASK_PROFILE_NAME, SCHED_COMPARE_VECTOR_TASKS,
            SCHED_COMPARE_SCALAR_TASKS, SCHED_COMPARE_PHASES);
    return;
  }
#endif

  kprintf("benchmark demo armed profile=%s mode=benchmark tasks=%d prompt=off\n",
          TASK_PROFILE_NAME,
#ifdef CONFIG_RVV
          13
#else
          3
#endif
  );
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

#ifdef CONFIG_RVV
static const char *sched_compare_policy_name(enum sched_policy policy) {
  return policy == SCHED_POLICY_VECTOR_AWARE ? "vector-aware" : "baseline";
}

static void rvv_probe_task(struct rvv_probe_state *state) {
  unsigned int hart = 0;

  if (state == NULL) {
    return;
  }

  (void)gethid(&hart);
  printf("Task %s: Created! priority=%d hart=%d lane0=%d\n", state->name,
         (int)RVV_TEST_PRIORITY, (int)hart, state->expected_lane0);

  for (uint32_t iter = 0; iter < RVV_TEST_ITERATIONS; iter++) {
    int failed = 0;

    rvv_probe_seed_registers(state->expected_lane0);
    for (uint32_t round = 0; round < RVV_TEST_ROUNDS_PER_ITERATION; round++) {
      task_delay(TASK_REPORT_INTERVAL);
      if (rvv_probe_validate_registers(state->expected_lane0) != 0) {
        failed = 1;
        break;
      }
    }

    if (failed) {
      state->failures++;
      printf("rvv-context-check task=%s iter=%d result=fail\n", state->name,
             (int)iter);
    }
    state->iterations_done = iter + 1U;
    task_delay(RVV_TEST_DELAY);
  }

  printf("rvv-context-task task=%s iterations=%d failures=%d result=%s\n",
         state->name, (int)state->iterations_done, (int)state->failures,
         state->failures == 0U ? "ok" : "fail");

  while (1) {
    task_delay(TASK_REPORT_INTERVAL);
  }
}

static void task_rvv_a(void) { rvv_probe_task(&g_rvv_probe_a); }

static void task_rvv_b(void) { rvv_probe_task(&g_rvv_probe_b); }

static void task_rvv_c(void) { rvv_probe_task(&g_rvv_probe_c); }

static void task_rvv_d(void) { rvv_probe_task(&g_rvv_probe_d); }

static void task_rvv_e(void) { rvv_probe_task(&g_rvv_probe_e); }

static void task_rvv_f(void) { rvv_probe_task(&g_rvv_probe_f); }

static void task_rvv_g(void) { rvv_probe_task(&g_rvv_probe_g); }

static void task_rvv_h(void) { rvv_probe_task(&g_rvv_probe_h); }

static void task_rvv_i(void) { rvv_probe_task(&g_rvv_probe_i); }

static void sched_compare_vector_task(struct sched_compare_task_state *state) {
  uint32_t seen_generation = 0U;

  if (state == NULL) {
    return;
  }

  printf("Task %s: Created! mode=sched-compare fill=%d\n", state->name,
         state->fill_value);

  while (1) {
    if (g_sched_compare_shutdown != 0U) {
      proc_exit(0);
    }
    uint32_t generation = g_sched_compare_phase.start_generation;

    if (generation != 0U && generation != seen_generation &&
        g_sched_compare_phase.running != 0U) {
      int failed = 0;

      seen_generation = generation;
      rvv_probe_seed_registers(state->fill_value);
      for (uint32_t round = 0; round < RVV_TEST_ROUNDS_PER_ITERATION; round++) {
        task_delay(TASK_REPORT_INTERVAL);
        if (rvv_probe_validate_registers(state->fill_value) != 0) {
          failed = 1;
          break;
        }
      }
      state->completed_generation = generation;
      if (failed) {
        __sync_fetch_and_add(&g_sched_compare_phase.total_failures, 1U);
        printf("sched-compare-check task=%s generation=%d policy=%s result=fail\n",
               state->name, (int)generation,
               sched_compare_policy_name(g_sched_compare_phase.policy));
      }
      __sync_fetch_and_add(&g_sched_compare_phase.completed_tasks, 1U);
    }

    task_delay(TASK_REPORT_INTERVAL);
  }
}

static void task_sched_compare_rvv_a(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[0]);
}
static void task_sched_compare_rvv_b(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[1]);
}
static void task_sched_compare_rvv_c(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[2]);
}
static void task_sched_compare_rvv_d(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[3]);
}
static void task_sched_compare_rvv_e(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[4]);
}
static void task_sched_compare_rvv_f(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[5]);
}
static void task_sched_compare_rvv_g(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[6]);
}
static void task_sched_compare_rvv_h(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[7]);
}
static void task_sched_compare_rvv_i(void) {
  sched_compare_vector_task(&g_sched_compare_tasks[8]);
}

static void task_sched_compare_scalar_l1(void) {
  while (g_sched_compare_shutdown == 0U) {
    task_delay(TASK_LOW_DELAY);
  }
  proc_exit(0);
}

static void task_sched_compare_scalar_l2(void) {
  while (g_sched_compare_shutdown == 0U) {
    task_delay(TASK_MID_DELAY);
  }
  proc_exit(0);
}

static void task_sched_compare_scalar_l4(void) {
  while (g_sched_compare_shutdown == 0U) {
    task_delay(TASK_HIGH_DELAY);
  }
  proc_exit(0);
}

static int run_sched_compare_once(void) {
  static const enum sched_policy phases[SCHED_COMPARE_PHASES] = {
      SCHED_POLICY_BASELINE,
      SCHED_POLICY_VECTOR_AWARE,
  };
  struct sched_compare_phase_result phase_results[SCHED_COMPARE_PHASES];

  for (int i = 0; i < SCHED_COMPARE_PHASES; i++) {
    enum sched_policy policy = phases[i];
    uint64_t cycle_begin;
    uint64_t cycle_end;

    g_sched_compare_phase.completed_tasks = 0U;
    g_sched_compare_phase.total_failures = 0U;
    g_sched_compare_phase.running = 0U;
    g_sched_compare_phase.done = 0U;
    g_sched_compare_phase.policy = policy;

    if (hpc_set_policy((int)policy) != 0) {
      user_fail("sched compare set policy failed");
    }
    if (stats_reset() != 0) {
      user_fail("sched compare stats_reset failed");
    }

    g_sched_compare_phase.result.policy_name = sched_compare_policy_name(policy);
    cycle_begin = user_cycle_now();
    g_sched_compare_phase.running = 1U;
    g_sched_compare_phase.start_generation++;

    while (g_sched_compare_phase.completed_tasks < SCHED_COMPARE_VECTOR_TASKS) {
      task_delay(TASK_REPORT_INTERVAL);
    }

    cycle_end = user_cycle_now();
    g_sched_compare_phase.running = 0U;
    g_sched_compare_phase.done = 1U;
    g_sched_compare_phase.result.total_failures =
        g_sched_compare_phase.total_failures;
    if (hpc_get_stats(&g_sched_compare_phase.result.stats) != 0) {
      user_fail("sched compare get_stats failed");
    }

    sched_compare_result_copy(&phase_results[i], &g_sched_compare_phase.result);
    capture_sched_compare_task_stats_or_panic(&phase_results[i]);
    sched_compare_emit_phase_result(
        phase_results[i].policy_name, cycle_end - cycle_begin,
        &phase_results[i].stats, phase_results[i].total_failures);
    if (phase_results[i].total_failures != 0U) {
      return -1;
    }
  }

  for (int i = 0; i < SCHED_COMPARE_PHASES; i++) {
    emit_sched_compare_task_stats(&phase_results[i]);
  }
  sched_compare_emit_summary(&phase_results[0], &phase_results[1]);
  return 0;
}

static void task_sched_compare_launcher(void) {
  g_sched_compare_shutdown = 0U;
  if (run_sched_compare_once() != 0) {
    g_sched_compare_shutdown = 1U;
    proc_exit(-1);
  }
  g_sched_compare_shutdown = 1U;
  proc_exit(0);
}

static void task_hpc_worker_0(void) { hpc_worker_loop(0); }
static void task_hpc_worker_1(void) { hpc_worker_loop(1); }
static void task_hpc_worker_2(void) { hpc_worker_loop(2); }
static void task_hpc_worker_3(void) { hpc_worker_loop(3); }
static void task_hpc_worker_4(void) { hpc_worker_loop(4); }
static void task_hpc_worker_5(void) { hpc_worker_loop(5); }
static void task_hpc_worker_6(void) { hpc_worker_loop(6); }
static void task_hpc_worker_7(void) { hpc_worker_loop(7); }

static void task_prog_schedcmp(void) {
  static const char *const compare_rvv_programs[] = {
      "_cmprvva", "_cmprvvb", "_cmprvvc", "_cmprvvd", "_cmprvve",
      "_cmprvvf", "_cmprvvg", "_cmprvvh", "_cmprvvi",
  };
  int child_count = 0;
  int reap_status = 0;
  int run_status = 0;

  g_sched_compare_shutdown = 0U;
  for (int i = 0; i < SCHED_COMPARE_VECTOR_TASKS; i++) {
    g_sched_compare_tasks[i].completed_generation = 0U;
    if (spawn_internal_program(compare_rvv_programs[i]) < 0) {
      g_sched_compare_shutdown = 1U;
      proc_exit(-1);
    }
    child_count++;
  }
  if (spawn_internal_program("_cmpl1") < 0) {
    g_sched_compare_shutdown = 1U;
    proc_exit(-1);
  }
  child_count++;
  if (spawn_internal_program("_cmpl2") < 0) {
    g_sched_compare_shutdown = 1U;
    proc_exit(-1);
  }
  child_count++;
  if (spawn_internal_program("_cmpl4") < 0) {
    g_sched_compare_shutdown = 1U;
    proc_exit(-1);
  }
  child_count++;

  run_status = run_sched_compare_once();
  g_sched_compare_shutdown = 1U;
  for (int reaped = 0; reaped < child_count;) {
    int pid = waitpid(-1, &reap_status);

    if (pid >= 0) {
      reaped++;
    } else {
      break;
    }
  }
  proc_exit(run_status == 0 ? 0 : -1);
}

static void start_sched_compare_flow(void) {
  static task_entry_t const compare_rvv_entries[] = {
      task_sched_compare_rvv_a, task_sched_compare_rvv_b,
      task_sched_compare_rvv_c, task_sched_compare_rvv_d,
      task_sched_compare_rvv_e, task_sched_compare_rvv_f,
      task_sched_compare_rvv_g, task_sched_compare_rvv_h,
      task_sched_compare_rvv_i,
  };

  for (int i = 0; i < SCHED_COMPARE_VECTOR_TASKS; i++) {
    g_sched_compare_tasks[i].completed_generation = 0U;
    create_task_or_panic(compare_rvv_entries[i], RVV_TEST_PRIORITY,
                         TASK_FLAG_VECTOR);
  }
  create_task_or_panic(task_sched_compare_scalar_l1, RVV_TEST_PRIORITY, 0U);
  create_task_or_panic(task_sched_compare_scalar_l2, RVV_TEST_PRIORITY, 0U);
  create_task_or_panic(task_sched_compare_scalar_l4, RVV_TEST_PRIORITY, 0U);
  create_task_or_panic(task_sched_compare_launcher, TASK_HIGH_PRIORITY, 0U);
}

static int run_hpc_bench_once(void) {
  struct hpc_stats stats;
  uint64_t cycle_begin;
  uint64_t cycle_end;

  hpc_bench_init_jobs();

  if (hpc_runtime_wait_until_ready() != 0) {
    return -1;
  }

  hpc_smoke_reset(&g_hpc_smoke_state);
  if (stats_reset() != 0) {
    return -1;
  }

  cycle_begin = user_cycle_now();
  if (hpc_parallel_for(0, HPC_SMOKE_LENGTH, HPC_SMOKE_GRAIN, hpc_smoke_kernel,
                       (void *)&g_hpc_smoke_state) != 0) {
    return -1;
  }
  if (hpc_barrier() != 0) {
    return -1;
  }
  cycle_end = user_cycle_now();

  hpc_smoke_validate_or_panic(&g_hpc_smoke_state);
  if (hpc_get_stats(&stats) != 0) {
    return -1;
  }

  printf("hpc-smoke workers=%d participated=%d chunks=%d cycles=%ld vector_switches=%d vector_mixed_switches=%d result=ok\n",
         HPC_SMOKE_WORKERS, (int)g_hpc_smoke_state.participating_workers,
         (int)g_hpc_smoke_state.chunks_completed,
         (long)(cycle_end - cycle_begin), (int)stats.vector_switches,
         (int)stats.vector_mixed_switches);

  if (hpc_bench_run_series(&g_hpc_vecadd_scalar_series, hpc_bench_prepare_vecadd,
                           hpc_bench_run_vecadd_scalar, hpc_bench_no_validate,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_scalar_cycles = g_hpc_vecadd_scalar_series.median.cycles;
  stats = g_hpc_vecadd_scalar_series.median.stats;
  user_emit_bench_samples_line("vecadd", "scalar", &g_hpc_vecadd_scalar_series);
  hpc_emit_kernel_result("vecadd", "scalar", g_hpc_vecadd_scalar_cycles, &stats);

#ifdef CONFIG_RVV
  if (hpc_bench_run_series(&g_hpc_vecadd_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_vecadd_rvv,
                           hpc_bench_validate_vecadd_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_rvv_cycles = g_hpc_vecadd_rvv_series.median.cycles;
  stats = g_hpc_vecadd_rvv_series.median.stats;
  user_emit_bench_samples_line("vecadd", "rvv", &g_hpc_vecadd_rvv_series);
  hpc_emit_kernel_result("vecadd", "rvv", g_hpc_vecadd_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_vecadd_parallel_series,
                           hpc_bench_no_prepare, hpc_bench_run_vecadd_parallel,
                           hpc_bench_validate_vecadd_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_parallel_cycles = g_hpc_vecadd_parallel_series.median.cycles;
  stats = g_hpc_vecadd_parallel_series.median.stats;
  user_emit_bench_samples_line("vecadd", "parallel-rvv",
                               &g_hpc_vecadd_parallel_series);
  hpc_emit_kernel_result("vecadd", "parallel-rvv",
                         g_hpc_vecadd_parallel_cycles, &stats);
  user_emit_bench_summary_line("vecadd", HPC_VECADD_LENGTH,
                               g_hpc_vecadd_scalar_cycles,
                               g_hpc_vecadd_rvv_cycles,
                               g_hpc_vecadd_parallel_cycles);
#endif

  if (hpc_bench_run_series(&g_hpc_saxpy_scalar_series, hpc_bench_prepare_saxpy,
                           hpc_bench_run_saxpy_scalar, hpc_bench_no_validate,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_scalar_cycles = g_hpc_saxpy_scalar_series.median.cycles;
  stats = g_hpc_saxpy_scalar_series.median.stats;
  user_emit_bench_samples_line("saxpy", "scalar", &g_hpc_saxpy_scalar_series);
  hpc_emit_kernel_result("saxpy", "scalar", g_hpc_saxpy_scalar_cycles, &stats);

#ifdef CONFIG_RVV
  if (hpc_bench_run_series(&g_hpc_saxpy_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_saxpy_rvv,
                           hpc_bench_validate_saxpy_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_rvv_cycles = g_hpc_saxpy_rvv_series.median.cycles;
  stats = g_hpc_saxpy_rvv_series.median.stats;
  user_emit_bench_samples_line("saxpy", "rvv", &g_hpc_saxpy_rvv_series);
  hpc_emit_kernel_result("saxpy", "rvv", g_hpc_saxpy_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_saxpy_parallel_series,
                           hpc_bench_no_prepare, hpc_bench_run_saxpy_parallel,
                           hpc_bench_validate_saxpy_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_parallel_cycles = g_hpc_saxpy_parallel_series.median.cycles;
  stats = g_hpc_saxpy_parallel_series.median.stats;
  user_emit_bench_samples_line("saxpy", "parallel-rvv",
                               &g_hpc_saxpy_parallel_series);
  hpc_emit_kernel_result("saxpy", "parallel-rvv",
                         g_hpc_saxpy_parallel_cycles, &stats);
  user_emit_bench_summary_line("saxpy", HPC_SAXPY_LENGTH,
                               g_hpc_saxpy_scalar_cycles,
                               g_hpc_saxpy_rvv_cycles,
                               g_hpc_saxpy_parallel_cycles);
#endif

  if (hpc_bench_run_series(&g_hpc_stencil_scalar_series,
                           hpc_bench_prepare_stencil,
                           hpc_bench_run_stencil_scalar,
                           hpc_bench_no_validate, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_scalar_cycles = g_hpc_stencil_scalar_series.median.cycles;
  stats = g_hpc_stencil_scalar_series.median.stats;
  user_emit_bench_samples_line("stencil", "scalar",
                               &g_hpc_stencil_scalar_series);
  hpc_emit_kernel_result("stencil", "scalar", g_hpc_stencil_scalar_cycles,
                         &stats);

#ifdef CONFIG_RVV
  if (hpc_bench_run_series(&g_hpc_stencil_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_stencil_rvv,
                           hpc_bench_validate_stencil_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_rvv_cycles = g_hpc_stencil_rvv_series.median.cycles;
  stats = g_hpc_stencil_rvv_series.median.stats;
  user_emit_bench_samples_line("stencil", "rvv", &g_hpc_stencil_rvv_series);
  hpc_emit_kernel_result("stencil", "rvv", g_hpc_stencil_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_stencil_parallel_series,
                           hpc_bench_no_prepare, hpc_bench_run_stencil_parallel,
                           hpc_bench_validate_stencil_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_parallel_cycles = g_hpc_stencil_parallel_series.median.cycles;
  stats = g_hpc_stencil_parallel_series.median.stats;
  user_emit_bench_samples_line("stencil", "parallel-rvv",
                               &g_hpc_stencil_parallel_series);
  hpc_emit_kernel_result("stencil", "parallel-rvv",
                         g_hpc_stencil_parallel_cycles, &stats);
  user_emit_bench_summary_line("stencil", HPC_STENCIL_LENGTH,
                               g_hpc_stencil_scalar_cycles,
                               g_hpc_stencil_rvv_cycles,
                               g_hpc_stencil_parallel_cycles);
#endif

  if (hpc_bench_run_series(&g_hpc_dot_scalar_series, hpc_bench_prepare_dot,
                           hpc_bench_run_dot_scalar, hpc_bench_no_validate,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_dot_scalar_cycles = g_hpc_dot_scalar_series.median.cycles;
  stats = g_hpc_dot_scalar_series.median.stats;
  user_emit_bench_samples_line("dot", "scalar", &g_hpc_dot_scalar_series);
  hpc_emit_kernel_result("dot", "scalar", g_hpc_dot_scalar_cycles, &stats);

#ifdef CONFIG_RVV
  if (hpc_bench_run_series(&g_hpc_dot_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_dot_rvv, hpc_bench_validate_dot_rvv,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_dot_rvv_cycles = g_hpc_dot_rvv_series.median.cycles;
  stats = g_hpc_dot_rvv_series.median.stats;
  user_emit_bench_samples_line("dot", "rvv", &g_hpc_dot_rvv_series);
  hpc_emit_kernel_result("dot", "rvv", g_hpc_dot_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_dot_parallel_series, hpc_bench_prepare_dot,
                           hpc_bench_run_dot_parallel,
                           hpc_bench_validate_dot_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_dot_parallel_cycles = g_hpc_dot_parallel_series.median.cycles;
  stats = g_hpc_dot_parallel_series.median.stats;
  user_emit_bench_samples_line("dot", "parallel-rvv",
                               &g_hpc_dot_parallel_series);
  hpc_emit_kernel_result("dot", "parallel-rvv", g_hpc_dot_parallel_cycles,
                         &stats);
  user_emit_bench_summary_line("dot", HPC_DOT_LENGTH, g_hpc_dot_scalar_cycles,
                               g_hpc_dot_rvv_cycles,
                               g_hpc_dot_parallel_cycles);

  if (hpc_bench_run_series(&g_hpc_matvec_scalar_series,
                           hpc_bench_prepare_matvec,
                           hpc_bench_run_matvec_scalar,
                           hpc_bench_no_validate, NULL) != 0) {
    return -1;
  }
  g_hpc_matvec_scalar_cycles = g_hpc_matvec_scalar_series.median.cycles;
  stats = g_hpc_matvec_scalar_series.median.stats;
  user_emit_bench_samples_line("matvec", "scalar",
                               &g_hpc_matvec_scalar_series);
  hpc_emit_kernel_result("matvec", "scalar", g_hpc_matvec_scalar_cycles,
                         &stats);

  if (hpc_bench_run_series(&g_hpc_matvec_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_matvec_rvv,
                           hpc_bench_validate_matvec_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_matvec_rvv_cycles = g_hpc_matvec_rvv_series.median.cycles;
  stats = g_hpc_matvec_rvv_series.median.stats;
  user_emit_bench_samples_line("matvec", "rvv", &g_hpc_matvec_rvv_series);
  hpc_emit_kernel_result("matvec", "rvv", g_hpc_matvec_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_matvec_parallel_series,
                           hpc_bench_no_prepare, hpc_bench_run_matvec_parallel,
                           hpc_bench_validate_matvec_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_matvec_parallel_cycles = g_hpc_matvec_parallel_series.median.cycles;
  stats = g_hpc_matvec_parallel_series.median.stats;
  user_emit_bench_samples_line("matvec", "parallel-rvv",
                               &g_hpc_matvec_parallel_series);
  hpc_emit_kernel_result("matvec", "parallel-rvv",
                         g_hpc_matvec_parallel_cycles, &stats);
  user_emit_bench_summary_line("matvec", HPC_MATVEC_ROWS,
                               g_hpc_matvec_scalar_cycles,
                               g_hpc_matvec_rvv_cycles,
                               g_hpc_matvec_parallel_cycles);

  user_emit_benchmark_table_line("vecadd", g_hpc_vecadd_scalar_cycles,
                                 g_hpc_vecadd_rvv_cycles,
                                 g_hpc_vecadd_parallel_cycles);
  user_emit_benchmark_table_line("saxpy", g_hpc_saxpy_scalar_cycles,
                                 g_hpc_saxpy_rvv_cycles,
                                 g_hpc_saxpy_parallel_cycles);
  user_emit_benchmark_table_line("stencil", g_hpc_stencil_scalar_cycles,
                                 g_hpc_stencil_rvv_cycles,
                                 g_hpc_stencil_parallel_cycles);
  user_emit_benchmark_table_line("dot", g_hpc_dot_scalar_cycles,
                                 g_hpc_dot_rvv_cycles,
                                 g_hpc_dot_parallel_cycles);
  user_emit_benchmark_table_line("matvec", g_hpc_matvec_scalar_cycles,
                                 g_hpc_matvec_rvv_cycles,
                                 g_hpc_matvec_parallel_cycles);
#endif
  return 0;
}

static void task_hpc_launcher(void) {
  int status = run_hpc_bench_once();

  hpc_runtime_request_shutdown();
  proc_exit(status == 0 ? 0 : -1);
}

static void task_prog_hpc(void) {
  static const char *const worker_programs[] = {
      "_hpcw0", "_hpcw1", "_hpcw2", "_hpcw3",
      "_hpcw4", "_hpcw5", "_hpcw6", "_hpcw7",
  };
  int child_count = 0;
  int reap_status = 0;
  int run_status = 0;

  hpc_runtime_reset();
  if (hpc_runtime_set_worker_count(HPC_SMOKE_WORKERS) != 0) {
    proc_exit(-1);
  }
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    if (spawn_internal_program(worker_programs[i]) < 0) {
      hpc_runtime_request_shutdown();
      proc_exit(-1);
    }
    child_count++;
  }

  run_status = run_hpc_bench_once();
  hpc_runtime_request_shutdown();
  for (int reaped = 0; reaped < child_count;) {
    int pid = waitpid(-1, &reap_status);

    if (pid >= 0) {
      reaped++;
    } else {
      break;
    }
  }
  proc_exit(run_status == 0 ? 0 : -1);
}

static void task_rvv_reporter(void) {
  while (1) {
    if (g_rvv_report_emitted == 0U) {
      uint32_t completed = 0U;
      uint32_t total_failures = 0U;

      for (size_t i = 0; i < sizeof(g_rvv_probes) / sizeof(g_rvv_probes[0]);
           i++) {
        total_failures += g_rvv_probes[i]->failures;
        if (g_rvv_probes[i]->iterations_done >= RVV_TEST_ITERATIONS) {
          completed++;
        }
      }

      if (completed == sizeof(g_rvv_probes) / sizeof(g_rvv_probes[0])) {
        g_rvv_report_emitted = 1U;
        printf("rvv-context-summary corruption_mode=%s total_failures=%d result=%s\n",
               sched_rvv_context_corruption_mode() ? "on" : "off",
               (int)total_failures, total_failures != 0U ? "fail" : "ok");
      }
    }
    task_delay(TASK_REPORT_INTERVAL);
  }
}
#endif

// 实验任务入口，创建软件定时器和前后台任务。
void os_main(void) {
  enum user_mode mode = normalize_user_mode(select_user_mode());
  enum sched_policy policy = select_sched_policy();

  memfs_init();
  if (user_program_create_images() != 0) {
    panic("user program images");
  }
  if (sched_set_policy(policy) != 0) {
    panic("sched_set_policy failed");
  }

  emit_ready_banner(mode);
  start_selected_user_mode(mode);
  emit_mode_armed(mode);
}
