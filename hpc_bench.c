#include "os.h"
#include "user_api.h"

#ifndef TASK_BENCH_WARMUP
#define TASK_BENCH_WARMUP 1
#endif

#ifndef TASK_BENCH_SAMPLES
#define TASK_BENCH_SAMPLES 5
#endif

#if TASK_BENCH_SAMPLES <= 0
#error "TASK_BENCH_SAMPLES must be positive"
#endif

static struct bench_run_result g_bench_runs[TASK_BENCH_SAMPLES];

static void bench_sort_runs_by_cycles(struct bench_run_result *runs,
                                      int count) {
  if (runs == NULL || count <= 1) {
    return;
  }

  for (int i = 0; i < count - 1; i++) {
    for (int j = i + 1; j < count; j++) {
      if (runs[j].cycles < runs[i].cycles) {
        struct bench_run_result tmp = runs[i];

        runs[i] = runs[j];
        runs[j] = tmp;
      }
    }
  }
}

int hpc_bench_run_series(struct bench_series_result *series,
                         hpc_bench_hook_t prepare, hpc_bench_hook_t run,
                         hpc_bench_hook_t validate, void *arg) {
  if (series == NULL || run == NULL) {
    return -1;
  }

  for (int warmup = 0; warmup < TASK_BENCH_WARMUP; warmup++) {
    uint64_t cycle_begin;
    uint64_t cycle_end;

    if (prepare != NULL && prepare(arg) != 0) {
      return -1;
    }
    if (stats_reset() != 0) {
      return -1;
    }
    cycle_begin = user_cycle_now();
    if (run(arg) != 0) {
      return -1;
    }
    cycle_end = user_cycle_now();
    if (validate != NULL && validate(arg) != 0) {
      return -1;
    }
    (void)cycle_begin;
    (void)cycle_end;
  }

  for (int sample = 0; sample < TASK_BENCH_SAMPLES; sample++) {
    uint64_t cycle_begin;
    uint64_t cycle_end;

    if (prepare != NULL && prepare(arg) != 0) {
      return -1;
    }
    if (stats_reset() != 0) {
      return -1;
    }
    cycle_begin = user_cycle_now();
    if (run(arg) != 0) {
      return -1;
    }
    cycle_end = user_cycle_now();
    if (validate != NULL && validate(arg) != 0) {
      return -1;
    }
    g_bench_runs[sample].cycles = cycle_end - cycle_begin;
    if (hpc_get_stats(&g_bench_runs[sample].stats) != 0) {
      return -1;
    }
  }

  bench_sort_runs_by_cycles(g_bench_runs, TASK_BENCH_SAMPLES);
  series->best = g_bench_runs[0];
  series->median = g_bench_runs[TASK_BENCH_SAMPLES / 2];
  series->worst = g_bench_runs[TASK_BENCH_SAMPLES - 1];
  return 0;
}
