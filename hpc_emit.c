#include "os.h"
#include "user_api.h"

#ifndef TASK_BENCH_WARMUP
#define TASK_BENCH_WARMUP 1
#endif

#ifndef TASK_BENCH_SAMPLES
#define TASK_BENCH_SAMPLES 5
#endif

int hpc_speedup_milli(uint64_t baseline_cycles, uint64_t candidate_cycles) {
  if (candidate_cycles == 0U) {
    return 0;
  }

  return (int)((baseline_cycles * 1000U) / candidate_cycles);
}

void user_emit_kv_int(const char *key, int value) {
  if (key == NULL) {
    return;
  }

  printf("%s=%d\n", key, value);
}

void user_emit_kv_u64(const char *key, uint64_t value) {
  if (key == NULL) {
    return;
  }

  printf("%s=%llu\n", key, (unsigned long long)value);
}

void user_emit_benchmark_contract_line(
    const char *kernel, const char *variant, uint64_t cycles,
    uint32_t context_switches, uint32_t vector_saves, uint32_t vector_restores,
    uint64_t scheduler_cycles, const char *result) {
  const char *kernel_name = (kernel == NULL) ? "unknown" : kernel;
  const char *variant_name = (variant == NULL) ? "unknown" : variant;
  const char *result_name = (result == NULL) ? "unknown" : result;

  printf("kernel=%s variant=%s cycles=%llu context_switches=%d "
         "vector_saves=%d vector_restores=%d scheduler_cycles=%llu result=%s\n",
         kernel_name, variant_name, (unsigned long long)cycles,
         (int)context_switches, (int)vector_saves, (int)vector_restores,
         (unsigned long long)scheduler_cycles, result_name);
}

void user_emit_bench_samples_line(const char *kernel, const char *variant,
                                  const struct bench_series_result *series) {
  const char *kernel_name = (kernel == NULL) ? "unknown" : kernel;
  const char *variant_name = (variant == NULL) ? "unknown" : variant;

  if (series == NULL) {
    return;
  }

  printf("bench-samples kernel=%s variant=%s warmup=%d samples=%d "
         "c=%llu,%llu,%llu ctx=%d,%d,%d vs=%d,%d,%d vr=%d,%d,%d "
         "sc=%llu,%llu,%llu result=ok\n",
         kernel_name, variant_name, TASK_BENCH_WARMUP, TASK_BENCH_SAMPLES,
         (unsigned long long)series->best.cycles,
         (unsigned long long)series->median.cycles,
         (unsigned long long)series->worst.cycles,
         (int)series->best.stats.total_context_switches,
         (int)series->median.stats.total_context_switches,
         (int)series->worst.stats.total_context_switches,
         (int)series->best.stats.total_vector_saves,
         (int)series->median.stats.total_vector_saves,
         (int)series->worst.stats.total_vector_saves,
         (int)series->best.stats.total_vector_restores,
         (int)series->median.stats.total_vector_restores,
         (int)series->worst.stats.total_vector_restores,
         (unsigned long long)series->best.stats.scheduler_cycles,
         (unsigned long long)series->median.stats.scheduler_cycles,
         (unsigned long long)series->worst.stats.scheduler_cycles);
}

void user_emit_bench_summary_line(const char *kernel, int length,
                                  uint64_t scalar_cycles, uint64_t rvv_cycles,
                                  uint64_t parallel_cycles) {
  const char *kernel_name = (kernel == NULL) ? "unknown" : kernel;

  printf("bench-summary kernel=%s n=%d aggregation=median scalar_cycles=%llu "
         "rvv_cycles=%llu parallel_rvv_cycles=%llu speedup_rvv_milli=%d "
         "speedup_parallel_milli=%d result=ok\n",
         kernel_name, length, (unsigned long long)scalar_cycles,
         (unsigned long long)rvv_cycles, (unsigned long long)parallel_cycles,
         hpc_speedup_milli(scalar_cycles, rvv_cycles),
         hpc_speedup_milli(scalar_cycles, parallel_cycles));
}

void user_emit_benchmark_table_line(const char *kernel, uint64_t scalar_cycles,
                                    uint64_t rvv_cycles,
                                    uint64_t parallel_cycles) {
  const char *kernel_name = (kernel == NULL) ? "unknown" : kernel;

  printf("benchmark-table kernel=%s aggregation=median scalar=%llu rvv=%llu "
         "parallel_rvv=%llu speedup_rvv_milli=%d speedup_parallel_milli=%d\n",
         kernel_name, (unsigned long long)scalar_cycles,
         (unsigned long long)rvv_cycles, (unsigned long long)parallel_cycles,
         hpc_speedup_milli(scalar_cycles, rvv_cycles),
         hpc_speedup_milli(scalar_cycles, parallel_cycles));
}

void user_emit_task_stats_line(const char *label,
                               const struct hpc_task_stats *stats) {
  const char *name = (label == NULL) ? "unknown" : label;

  if (stats == NULL) {
    return;
  }

  printf("task-stats label=%s task_id=%d priority=%d flags=0x%x run_count=%d "
         "run_cycles=%llu context_switches=%d preemptions=%d vector_saves=%d "
         "vector_restores=%d\n",
         name, (int)stats->task_id, (int)stats->priority,
         (unsigned)stats->flags, (int)stats->run_count,
         (unsigned long long)stats->run_cycles, (int)stats->context_switches,
         (int)stats->preemptions, (int)stats->vector_saves,
         (int)stats->vector_restores);
}

void user_emit_stats_contract_probe(const char *label) {
  const char *probe_label = (label == NULL) ? "unknown" : label;
  int reset_1 = stats_reset();
  int dump_1 = stats_dump();
  int reset_2 = stats_reset();
  int dump_2 = stats_dump();

  (void)probe_label;
  (void)reset_1;
  (void)dump_1;
  (void)reset_2;
  (void)dump_2;
}
