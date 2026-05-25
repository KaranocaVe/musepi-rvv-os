#include "task_runtime.h"
#include "user_api.h"

#ifdef CONFIG_RVV

extern reg_t rvv_probe_expected_lane1(int fill_value);
extern reg_t rvv_probe_expected_lane2(int fill_value);
extern reg_t rvv_probe_expected_lane3(int fill_value);
extern void rvv_probe_seed_registers(int fill_value);
extern int rvv_probe_validate_registers(int fill_value);

struct sched_compare_phase_result {
  const char *policy_name;
  uint32_t total_failures;
  struct hpc_stats stats;
  uint32_t task_count;
  struct hpc_task_stats task_stats[SCHED_COMPARE_MAX_TASKS];
};

struct sched_compare_task_state {
  const char *name;
  int fill_value;
};

static struct sched_compare_task_state g_sched_compare_tasks[] = {
    {"CMP-RVV-A", 11}, {"CMP-RVV-B", 13}, {"CMP-RVV-C", 17},
    {"CMP-RVV-D", 19}, {"CMP-RVV-E", 23}, {"CMP-RVV-F", 29},
    {"CMP-RVV-G", 31}, {"CMP-RVV-H", 37}, {"CMP-RVV-I", 41},
};

static const char *sched_compare_policy_name(enum sched_policy policy) {
  return policy == SCHED_POLICY_VECTOR_AWARE ? "vector-aware" : "baseline";
}

static void sched_compare_emit_phase_result(
    const char *policy_name, uint64_t cycles, const struct hpc_stats *stats,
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
         (int)failures, failures == 0U ? "ok" : "fail");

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

static void capture_sched_compare_task_stats_or_fail(
    struct sched_compare_phase_result *result) {
  uint32_t count = 0U;

  if (result == NULL) {
    puts("schedcmp failed");
    proc_exit(-1);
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

static void sched_compare_vector_task(struct sched_compare_task_state *state) {
  uint32_t seen_generation = 0U;

  if (state == NULL) {
    proc_exit(-1);
  }

  schedcmp_runtime_note_task_started();
  printf("Task %s: Created! mode=sched-compare fill=%d\n", state->name,
         state->fill_value);

  while (!schedcmp_runtime_is_shutdown()) {
    int generation = schedcmp_runtime_generation();

    if (generation > 0 && generation != (int)seen_generation) {
      int failed = 0;

      seen_generation = (uint32_t)generation;
      rvv_probe_seed_registers(state->fill_value);
      for (uint32_t round = 0; round < RVV_TEST_ROUNDS_PER_ITERATION; round++) {
        task_delay(TASK_REPORT_INTERVAL);
        if (rvv_probe_validate_registers(state->fill_value) != 0) {
          failed = 1;
          break;
        }
      }
      if (failed) {
        printf("sched-compare-check task=%s generation=%d policy=%s result=fail\n",
               state->name, generation,
               sched_compare_policy_name(
                   (enum sched_policy)schedcmp_runtime_policy()));
      }
      (void)schedcmp_runtime_complete(generation, failed);
    }
    task_delay(TASK_REPORT_INTERVAL);
  }

  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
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
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    task_delay(TASK_LOW_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

static void task_sched_compare_scalar_l2(void) {
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    task_delay(TASK_MID_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

static void task_sched_compare_scalar_l4(void) {
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    task_delay(TASK_HIGH_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

