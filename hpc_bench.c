#include "os.h"
#include "user_api.h"

#ifndef TASK_BENCH_WARMUP
#define TASK_BENCH_WARMUP 1
#endif

#ifndef TASK_BENCH_SAMPLES
#define TASK_BENCH_SAMPLES 5
#endif

#ifndef TASK_BENCH_SAMPLE_RETRIES
#define TASK_BENCH_SAMPLE_RETRIES 8
#endif

#if TASK_BENCH_SAMPLES <= 0
#error "TASK_BENCH_SAMPLES must be positive"
#endif

static struct bench_run_result g_bench_runs[TASK_BENCH_SAMPLES];

static int bench_capture_run(struct bench_run_result *run, hpc_bench_hook_t prepare,
                             hpc_bench_hook_t execute, hpc_bench_hook_t validate,
                             void *arg) {
  for (int attempt = 0; attempt < TASK_BENCH_SAMPLE_RETRIES; attempt++) {
    unsigned int begin_hart = 0U;
    unsigned int end_hart = 0U;
    uint64_t cycle_begin;
    uint64_t cycle_end;

    if (prepare != NULL && prepare(arg) != 0) {
      return -1;
    }
    if (stats_reset() != 0) {
      return -1;
    }
    if (gethid(&begin_hart) != 0) {
      return -1;
    }
    cycle_begin = user_cycle_now();
    if (execute(arg) != 0) {
      return -1;
    }
    cycle_end = user_cycle_now();
    if (gethid(&end_hart) != 0) {
      return -1;
    }
    if (validate != NULL && validate(arg) != 0) {
      return -1;
    }
    if (begin_hart != end_hart || cycle_end < cycle_begin) {
      continue;
    }

    run->cycles = cycle_end - cycle_begin;
    if (hpc_get_stats(&run->stats) != 0) {
      return -1;
    }
    return 0;
  }

  return -1;
}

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
    struct bench_run_result warmup_run;

    if (bench_capture_run(&warmup_run, prepare, run, validate, arg) != 0) {
      return -1;
    }
  }

  for (int sample = 0; sample < TASK_BENCH_SAMPLES; sample++) {
    if (bench_capture_run(&g_bench_runs[sample], prepare, run, validate, arg) !=
        0) {
      return -1;
    }
  }

  bench_sort_runs_by_cycles(g_bench_runs, TASK_BENCH_SAMPLES);
  series->best = g_bench_runs[0];
  series->median = g_bench_runs[TASK_BENCH_SAMPLES / 2];
  series->worst = g_bench_runs[TASK_BENCH_SAMPLES - 1];
  return 0;
}
