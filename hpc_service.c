#include "task_runtime.h"
#include "user_api.h"

#ifndef USER_RUNTIME_CREATE_TASK_OR_PANIC
#define USER_RUNTIME_CREATE_TASK_OR_PANIC user_runtime_create_task_or_panic
#endif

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
static struct hpc_vecadd_job g_hpc_vecadd_rvv_job;
static struct hpc_vecadd_job g_hpc_vecadd_parallel_job;
static struct hpc_saxpy_job g_hpc_saxpy_rvv_job;
static struct hpc_saxpy_job g_hpc_saxpy_parallel_job;
static struct hpc_stencil_job g_hpc_stencil_rvv_job;
static struct hpc_stencil_job g_hpc_stencil_parallel_job;
static struct hpc_matvec_job g_hpc_matvec_rvv_job;
static struct hpc_matvec_job g_hpc_matvec_parallel_job;
static struct bench_series_result g_hpc_vecadd_scalar_series;
static struct bench_series_result g_hpc_vecadd_rvv_series;
static struct bench_series_result g_hpc_vecadd_parallel_series;
static struct bench_series_result g_hpc_saxpy_scalar_series;
static struct bench_series_result g_hpc_saxpy_rvv_series;
static struct bench_series_result g_hpc_saxpy_parallel_series;
static struct bench_series_result g_hpc_stencil_scalar_series;
static struct bench_series_result g_hpc_stencil_rvv_series;
static struct bench_series_result g_hpc_stencil_parallel_series;
static struct bench_series_result g_hpc_dot_scalar_series;
static struct bench_series_result g_hpc_dot_rvv_series;
static struct bench_series_result g_hpc_dot_parallel_series;
static struct bench_series_result g_hpc_matvec_scalar_series;
static struct bench_series_result g_hpc_matvec_rvv_series;
static struct bench_series_result g_hpc_matvec_parallel_series;
static uint64_t g_hpc_vecadd_scalar_cycles;
static uint64_t g_hpc_vecadd_rvv_cycles;
static uint64_t g_hpc_vecadd_parallel_cycles;
static uint64_t g_hpc_saxpy_scalar_cycles;
static uint64_t g_hpc_saxpy_rvv_cycles;
static uint64_t g_hpc_saxpy_parallel_cycles;
static uint64_t g_hpc_stencil_scalar_cycles;
static uint64_t g_hpc_stencil_rvv_cycles;
static uint64_t g_hpc_stencil_parallel_cycles;
static uint64_t g_hpc_dot_scalar_cycles;
static uint64_t g_hpc_dot_rvv_cycles;
static uint64_t g_hpc_dot_parallel_cycles;
static uint64_t g_hpc_matvec_scalar_cycles;
static uint64_t g_hpc_matvec_rvv_cycles;
static uint64_t g_hpc_matvec_parallel_cycles;
static int g_hpc_dot_scalar_result;
static int g_hpc_dot_rvv_result;
static int g_hpc_dot_parallel_result;
static int g_hpc_worker_pids[HPC_SMOKE_WORKERS];

static void hpc_fail(void) {
  puts("hpc failed");
  proc_exit(-1);
}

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

static void hpc_smoke_validate(void) {
  int expected_chunks =
      (HPC_SMOKE_LENGTH + HPC_SMOKE_GRAIN - 1) / HPC_SMOKE_GRAIN;

  for (int i = 0; i < HPC_SMOKE_LENGTH; i++) {
    if (g_hpc_smoke_state.touched[i] != (uint32_t)(i + 1)) {
      hpc_fail();
    }
  }
  if ((int)g_hpc_smoke_state.chunks_completed != expected_chunks) {
    hpc_fail();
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

static void hpc_validate_i32_array(const int *actual, const int *expected,
                                   int length) {
  if (actual == NULL || expected == NULL) {
    hpc_fail();
  }
  for (int i = 0; i < length; i++) {
    if (actual[i] != expected[i]) {
      hpc_fail();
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
  partial = dot_rvv_kernel_range(worker_id, begin, end, arg);
  job->partials[worker_id] += partial;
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

static int hpc_bench_run_vecadd_rvv(void *arg) {
  (void)arg;
  vecadd_rvv_kernel_range(0, 0, HPC_VECADD_LENGTH, &g_hpc_vecadd_rvv_job);
  return 0;
}

static int hpc_bench_run_vecadd_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_VECADD_LENGTH, HPC_VECADD_GRAIN,
                       vecadd_rvv_kernel_range,
                       &g_hpc_vecadd_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_vecadd_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_vecadd_rvv_out, g_hpc_vecadd_scalar_out,
                         HPC_VECADD_LENGTH);
  return 0;
}

static int hpc_bench_validate_vecadd_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_vecadd_parallel_out, g_hpc_vecadd_scalar_out,
                         HPC_VECADD_LENGTH);
  return 0;
}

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

static int hpc_bench_run_saxpy_rvv(void *arg) {
  (void)arg;
  saxpy_rvv_kernel_range(0, 0, HPC_SAXPY_LENGTH, &g_hpc_saxpy_rvv_job);
  return 0;
}

static int hpc_bench_run_saxpy_parallel(void *arg) {
  (void)arg;
  if (hpc_parallel_for(0, HPC_SAXPY_LENGTH, HPC_SAXPY_GRAIN,
                       saxpy_rvv_kernel_range,
                       &g_hpc_saxpy_parallel_job) != 0) {
    return -1;
  }
  return hpc_barrier();
}

static int hpc_bench_validate_saxpy_rvv(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_saxpy_rvv_out, g_hpc_saxpy_scalar_out,
                         HPC_SAXPY_LENGTH);
  return 0;
}

static int hpc_bench_validate_saxpy_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_saxpy_parallel_out, g_hpc_saxpy_scalar_out,
                         HPC_SAXPY_LENGTH);
  return 0;
}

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
  hpc_validate_i32_array(g_hpc_stencil_rvv_out, g_hpc_stencil_scalar_out,
                         HPC_STENCIL_LENGTH);
  return 0;
}

static int hpc_bench_validate_stencil_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_stencil_parallel_out, g_hpc_stencil_scalar_out,
                         HPC_STENCIL_LENGTH);
  return 0;
}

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

static int hpc_bench_run_dot_rvv(void *arg) {
  (void)arg;
  g_hpc_dot_rvv_result =
      dot_rvv_kernel_range(0, 0, HPC_DOT_LENGTH, &g_hpc_dot_job);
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
  if (g_hpc_dot_rvv_result != g_hpc_dot_scalar_result) {
    hpc_fail();
  }
  return 0;
}

static int hpc_bench_validate_dot_parallel(void *arg) {
  (void)arg;
  if (g_hpc_dot_parallel_result != g_hpc_dot_scalar_result) {
    hpc_fail();
  }
  return 0;
}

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
  hpc_validate_i32_array(g_hpc_matvec_rvv_out, g_hpc_matvec_scalar_out,
                         HPC_MATVEC_ROWS);
  return 0;
}

static int hpc_bench_validate_matvec_parallel(void *arg) {
  (void)arg;
  hpc_validate_i32_array(g_hpc_matvec_parallel_out, g_hpc_matvec_scalar_out,
                         HPC_MATVEC_ROWS);
  return 0;
}

static int hpc_service_run_once(void) {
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
  hpc_smoke_validate();
  if (hpc_get_stats(&stats) != 0) {
    return -1;
  }
  printf("hpc-smoke workers=%d participated=%d chunks=%d cycles=%ld "
         "vector_switches=%d vector_mixed_switches=%d result=ok\n",
         HPC_SMOKE_WORKERS, (int)g_hpc_smoke_state.participating_workers,
         (int)g_hpc_smoke_state.chunks_completed,
         (long)(cycle_end - cycle_begin), (int)stats.vector_switches,
         (int)stats.vector_mixed_switches);

  if (hpc_bench_run_series(
          &g_hpc_vecadd_scalar_series, hpc_bench_prepare_vecadd,
          hpc_bench_run_vecadd_scalar, hpc_bench_no_validate, NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_scalar_cycles = g_hpc_vecadd_scalar_series.median.cycles;
  stats = g_hpc_vecadd_scalar_series.median.stats;
  user_emit_bench_samples_line("vecadd", "scalar", &g_hpc_vecadd_scalar_series);
  hpc_emit_kernel_result("vecadd", "scalar", g_hpc_vecadd_scalar_cycles,
                         &stats);

  if (hpc_bench_run_series(&g_hpc_vecadd_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_vecadd_rvv,
                           hpc_bench_validate_vecadd_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_rvv_cycles = g_hpc_vecadd_rvv_series.median.cycles;
  stats = g_hpc_vecadd_rvv_series.median.stats;
  user_emit_bench_samples_line("vecadd", "rvv", &g_hpc_vecadd_rvv_series);
  hpc_emit_kernel_result("vecadd", "rvv", g_hpc_vecadd_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_vecadd_parallel_series, hpc_bench_no_prepare,
                           hpc_bench_run_vecadd_parallel,
                           hpc_bench_validate_vecadd_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_vecadd_parallel_cycles = g_hpc_vecadd_parallel_series.median.cycles;
  stats = g_hpc_vecadd_parallel_series.median.stats;
  user_emit_bench_samples_line("vecadd", "parallel-rvv",
                               &g_hpc_vecadd_parallel_series);
  hpc_emit_kernel_result("vecadd", "parallel-rvv", g_hpc_vecadd_parallel_cycles,
                         &stats);
  user_emit_bench_summary_line(
      "vecadd", HPC_VECADD_LENGTH, g_hpc_vecadd_scalar_cycles,
      g_hpc_vecadd_rvv_cycles, g_hpc_vecadd_parallel_cycles);

  if (hpc_bench_run_series(&g_hpc_saxpy_scalar_series, hpc_bench_prepare_saxpy,
                           hpc_bench_run_saxpy_scalar, hpc_bench_no_validate,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_scalar_cycles = g_hpc_saxpy_scalar_series.median.cycles;
  stats = g_hpc_saxpy_scalar_series.median.stats;
  user_emit_bench_samples_line("saxpy", "scalar", &g_hpc_saxpy_scalar_series);
  hpc_emit_kernel_result("saxpy", "scalar", g_hpc_saxpy_scalar_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_saxpy_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_saxpy_rvv,
                           hpc_bench_validate_saxpy_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_rvv_cycles = g_hpc_saxpy_rvv_series.median.cycles;
  stats = g_hpc_saxpy_rvv_series.median.stats;
  user_emit_bench_samples_line("saxpy", "rvv", &g_hpc_saxpy_rvv_series);
  hpc_emit_kernel_result("saxpy", "rvv", g_hpc_saxpy_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_saxpy_parallel_series, hpc_bench_no_prepare,
                           hpc_bench_run_saxpy_parallel,
                           hpc_bench_validate_saxpy_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_saxpy_parallel_cycles = g_hpc_saxpy_parallel_series.median.cycles;
  stats = g_hpc_saxpy_parallel_series.median.stats;
  user_emit_bench_samples_line("saxpy", "parallel-rvv",
                               &g_hpc_saxpy_parallel_series);
  hpc_emit_kernel_result("saxpy", "parallel-rvv", g_hpc_saxpy_parallel_cycles,
                         &stats);
  user_emit_bench_summary_line(
      "saxpy", HPC_SAXPY_LENGTH, g_hpc_saxpy_scalar_cycles,
      g_hpc_saxpy_rvv_cycles, g_hpc_saxpy_parallel_cycles);

  if (hpc_bench_run_series(
          &g_hpc_stencil_scalar_series, hpc_bench_prepare_stencil,
          hpc_bench_run_stencil_scalar, hpc_bench_no_validate, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_scalar_cycles = g_hpc_stencil_scalar_series.median.cycles;
  stats = g_hpc_stencil_scalar_series.median.stats;
  user_emit_bench_samples_line("stencil", "scalar",
                               &g_hpc_stencil_scalar_series);
  hpc_emit_kernel_result("stencil", "scalar", g_hpc_stencil_scalar_cycles,
                         &stats);

  if (hpc_bench_run_series(&g_hpc_stencil_rvv_series, hpc_bench_no_prepare,
                           hpc_bench_run_stencil_rvv,
                           hpc_bench_validate_stencil_rvv, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_rvv_cycles = g_hpc_stencil_rvv_series.median.cycles;
  stats = g_hpc_stencil_rvv_series.median.stats;
  user_emit_bench_samples_line("stencil", "rvv", &g_hpc_stencil_rvv_series);
  hpc_emit_kernel_result("stencil", "rvv", g_hpc_stencil_rvv_cycles, &stats);

  if (hpc_bench_run_series(&g_hpc_stencil_parallel_series, hpc_bench_no_prepare,
                           hpc_bench_run_stencil_parallel,
                           hpc_bench_validate_stencil_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_stencil_parallel_cycles = g_hpc_stencil_parallel_series.median.cycles;
  stats = g_hpc_stencil_parallel_series.median.stats;
  user_emit_bench_samples_line("stencil", "parallel-rvv",
                               &g_hpc_stencil_parallel_series);
  hpc_emit_kernel_result("stencil", "parallel-rvv",
                         g_hpc_stencil_parallel_cycles, &stats);
  user_emit_bench_summary_line(
      "stencil", HPC_STENCIL_LENGTH, g_hpc_stencil_scalar_cycles,
      g_hpc_stencil_rvv_cycles, g_hpc_stencil_parallel_cycles);

  if (hpc_bench_run_series(&g_hpc_dot_scalar_series, hpc_bench_prepare_dot,
                           hpc_bench_run_dot_scalar, hpc_bench_no_validate,
                           NULL) != 0) {
    return -1;
  }
  g_hpc_dot_scalar_cycles = g_hpc_dot_scalar_series.median.cycles;
  stats = g_hpc_dot_scalar_series.median.stats;
  user_emit_bench_samples_line("dot", "scalar", &g_hpc_dot_scalar_series);
  hpc_emit_kernel_result("dot", "scalar", g_hpc_dot_scalar_cycles, &stats);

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
                               g_hpc_dot_rvv_cycles, g_hpc_dot_parallel_cycles);

  if (hpc_bench_run_series(
          &g_hpc_matvec_scalar_series, hpc_bench_prepare_matvec,
          hpc_bench_run_matvec_scalar, hpc_bench_no_validate, NULL) != 0) {
    return -1;
  }
  g_hpc_matvec_scalar_cycles = g_hpc_matvec_scalar_series.median.cycles;
  stats = g_hpc_matvec_scalar_series.median.stats;
  user_emit_bench_samples_line("matvec", "scalar", &g_hpc_matvec_scalar_series);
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

  if (hpc_bench_run_series(&g_hpc_matvec_parallel_series, hpc_bench_no_prepare,
                           hpc_bench_run_matvec_parallel,
                           hpc_bench_validate_matvec_parallel, NULL) != 0) {
    return -1;
  }
  g_hpc_matvec_parallel_cycles = g_hpc_matvec_parallel_series.median.cycles;
  stats = g_hpc_matvec_parallel_series.median.stats;
  user_emit_bench_samples_line("matvec", "parallel-rvv",
                               &g_hpc_matvec_parallel_series);
  hpc_emit_kernel_result("matvec", "parallel-rvv", g_hpc_matvec_parallel_cycles,
                         &stats);
  user_emit_bench_summary_line(
      "matvec", HPC_MATVEC_ROWS, g_hpc_matvec_scalar_cycles,
      g_hpc_matvec_rvv_cycles, g_hpc_matvec_parallel_cycles);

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
  return 0;
}

static void task_hpc_worker_0(void) { hpc_worker_loop(0); }
static void task_hpc_worker_1(void) { hpc_worker_loop(1); }
static void task_hpc_worker_2(void) { hpc_worker_loop(2); }
static void task_hpc_worker_3(void) { hpc_worker_loop(3); }
static void task_hpc_worker_4(void) { hpc_worker_loop(4); }
static void task_hpc_worker_5(void) { hpc_worker_loop(5); }
static void task_hpc_worker_6(void) { hpc_worker_loop(6); }
static void task_hpc_worker_7(void) { hpc_worker_loop(7); }

__attribute__((noinline)) static int hpc_spawn_worker_for_index(int index) {
  if (index == 0) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_0,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 1) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_1,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 2) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_2,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 3) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_3,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 4) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_4,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 5) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_5,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 6) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_6,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }
  if (index == 7) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_hpc_worker_7,
                                             HPC_WORKER_PRIORITY,
                                             TASK_FLAG_COMPUTE_BOUND |
                                                 TASK_FLAG_VECTOR);
  }

  return -1;
}

static void hpc_reap_workers(void) {
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    if (g_hpc_worker_pids[i] > 0) {
      int status = 0;

      (void)waitpid(g_hpc_worker_pids[i], &status);
      g_hpc_worker_pids[i] = 0;
    }
  }
}

int hpc_service_run(void) {
  hpc_runtime_reset();
  if (hpc_runtime_set_worker_count(HPC_SMOKE_WORKERS) != 0) {
    return -1;
  }
  for (int i = 0; i < HPC_SMOKE_WORKERS; i++) {
    g_hpc_worker_pids[i] = hpc_spawn_worker_for_index(i);
    if (g_hpc_worker_pids[i] < 0) {
      return -1;
    }
  }
  if (hpc_service_run_once() != 0) {
    hpc_runtime_request_shutdown();
    (void)hpc_runtime_wait_until_stopped();
    hpc_reap_workers();
    return -1;
  }
  hpc_runtime_request_shutdown();
  (void)hpc_runtime_wait_until_stopped();
  hpc_reap_workers();
  return 0;
}

#else

int hpc_service_run(void) { return -1; }

#endif
