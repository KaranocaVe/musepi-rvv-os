#include "task_runtime.h"
#include "user_api.h"

#ifndef USER_RUNTIME_CREATE_TASK_OR_PANIC
#define USER_RUNTIME_CREATE_TASK_OR_PANIC user_runtime_create_task_or_panic
#endif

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
  char name[16];
  int fill_value;
};

static struct sched_compare_task_state g_sched_compare_tasks[] = {
    {"CMP-RVV-A", 11}, {"CMP-RVV-B", 13}, {"CMP-RVV-C", 17},
    {"CMP-RVV-D", 19}, {"CMP-RVV-E", 23}, {"CMP-RVV-F", 29},
    {"CMP-RVV-G", 31}, {"CMP-RVV-H", 37}, {"CMP-RVV-I", 41},
};
static int g_sched_compare_vector_pids[SCHED_COMPARE_VECTOR_TASKS];
static int g_sched_compare_scalar_pids[SCHED_COMPARE_SCALAR_TASKS];

static const char *sched_compare_policy_name(enum sched_policy policy) {
  return policy == SCHED_POLICY_VECTOR_AWARE ? "vector-aware" : "baseline";
}

static void sched_compare_emit_phase_result(const char *policy_name,
                                            uint64_t cycles,
                                            const struct hpc_stats *stats,
                                            uint32_t failures) {
  const char *name = (policy_name == NULL) ? "unknown-policy" : policy_name;

  if (stats == NULL) {
    return;
  }

  printf("sched-compare-phase policy=%s cycles=%ld vector_switches=%d "
         "vector_mixed_switches=%d vector_affinity_hits=%d context_switches=%d "
         "scheduler_cycles=%ld failures=%d result=%s\n",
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

  printf("sched-compare-summary baseline_mixed=%d vector_aware_mixed=%d "
         "baseline_switches=%d vector_aware_switches=%d "
         "baseline_affinity_hits=%d vector_aware_affinity_hits=%d "
         "baseline_sched_cycles=%ld vector_aware_sched_cycles=%ld result=ok\n",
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

static void
emit_sched_compare_task_stats(const struct sched_compare_phase_result *result) {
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
        user_program_busy_delay((int)TASK_REPORT_INTERVAL);
        if (rvv_probe_validate_registers(state->fill_value) != 0) {
          failed = 1;
          break;
        }
      }
      if (failed) {
        printf(
            "sched-compare-check task=%s generation=%d policy=%s result=fail\n",
            state->name, generation,
            sched_compare_policy_name(
                (enum sched_policy)schedcmp_runtime_policy()));
      }
      (void)schedcmp_runtime_complete(generation, failed);
    }
    user_program_busy_delay((int)TASK_REPORT_INTERVAL);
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

__attribute__((noinline)) static int
sched_compare_spawn_vector_task_for_index(int index) {
  if (index == 0) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_a,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 1) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_b,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 2) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_c,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 3) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_d,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 4) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_e,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 5) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_f,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 6) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_g,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 7) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_h,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }
  if (index == 8) {
    return USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_rvv_i,
                                             RVV_TEST_PRIORITY,
                                             TASK_FLAG_VECTOR);
  }

  return -1;
}

static void sched_compare_reap_worker_set(int *pids, int count) {
  if (pids == NULL || count <= 0) {
    return;
  }

  for (int i = 0; i < count; i++) {
    if (pids[i] > 0) {
      int status = 0;

      (void)waitpid(pids[i], &status);
      pids[i] = 0;
    }
  }
}

static void task_sched_compare_scalar_l1(void) {
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    user_program_busy_delay(TASK_LOW_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

static void task_sched_compare_scalar_l2(void) {
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    user_program_busy_delay(TASK_MID_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

static void task_sched_compare_scalar_l4(void) {
  schedcmp_runtime_note_task_started();
  while (!schedcmp_runtime_is_shutdown()) {
    user_program_busy_delay(TASK_HIGH_DELAY);
  }
  schedcmp_runtime_note_task_stopped();
  proc_exit(0);
}

int sched_compare_service_run(void) {
  struct sched_compare_phase_result phase_results[SCHED_COMPARE_PHASES];

  schedcmp_runtime_reset();
  for (int i = 0; i < SCHED_COMPARE_VECTOR_TASKS; i++) {
    g_sched_compare_vector_pids[i] = sched_compare_spawn_vector_task_for_index(i);
    if (g_sched_compare_vector_pids[i] < 0) {
      return -1;
    }
  }
  g_sched_compare_scalar_pids[0] =
      USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_scalar_l1,
                                        RVV_TEST_PRIORITY, 0U);
  g_sched_compare_scalar_pids[1] =
      USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_scalar_l2,
                                        RVV_TEST_PRIORITY, 0U);
  g_sched_compare_scalar_pids[2] =
      USER_RUNTIME_CREATE_TASK_OR_PANIC(task_sched_compare_scalar_l4,
                                        RVV_TEST_PRIORITY, 0U);

  for (int i = 0; i < SCHED_COMPARE_PHASES; i++) {
    enum sched_policy policy =
        i == 0 ? SCHED_POLICY_BASELINE : SCHED_POLICY_VECTOR_AWARE;
    uint64_t cycle_begin;
    uint64_t cycle_end;

    if (hpc_set_policy((int)policy) != 0) {
      return -1;
    }
    if (stats_reset() != 0) {
      return -1;
    }
    phase_results[i].policy_name = sched_compare_policy_name(policy);
    cycle_begin = user_cycle_now();
    if (schedcmp_runtime_begin_phase((int)policy) < 0) {
      return -1;
    }

    while (schedcmp_runtime_completed_tasks() < SCHED_COMPARE_VECTOR_TASKS) {
      user_program_busy_delay((int)TASK_REPORT_INTERVAL);
    }

    cycle_end = user_cycle_now();
    phase_results[i].total_failures =
        (uint32_t)schedcmp_runtime_total_failures();
    if (hpc_get_stats(&phase_results[i].stats) != 0) {
      return -1;
    }
    capture_sched_compare_task_stats_or_fail(&phase_results[i]);
    sched_compare_emit_phase_result(
        phase_results[i].policy_name, cycle_end - cycle_begin,
        &phase_results[i].stats, phase_results[i].total_failures);
    if (phase_results[i].total_failures != 0U) {
      schedcmp_runtime_request_shutdown();
      (void)schedcmp_runtime_wait_until_stopped();
      sched_compare_reap_worker_set(g_sched_compare_vector_pids,
                                    SCHED_COMPARE_VECTOR_TASKS);
      sched_compare_reap_worker_set(g_sched_compare_scalar_pids,
                                    SCHED_COMPARE_SCALAR_TASKS);
      return -1;
    }
  }

  for (int i = 0; i < SCHED_COMPARE_PHASES; i++) {
    emit_sched_compare_task_stats(&phase_results[i]);
  }
  sched_compare_emit_summary(&phase_results[0], &phase_results[1]);
  schedcmp_runtime_request_shutdown();
  (void)schedcmp_runtime_wait_until_stopped();
  sched_compare_reap_worker_set(g_sched_compare_vector_pids,
                                SCHED_COMPARE_VECTOR_TASKS);
  sched_compare_reap_worker_set(g_sched_compare_scalar_pids,
                                SCHED_COMPARE_SCALAR_TASKS);
  return 0;
}

#else

int sched_compare_service_run(void) { return -1; }

#endif
