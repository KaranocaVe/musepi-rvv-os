#include "os.h"

struct schedcmp_runtime_state {
  volatile uint32_t generation;
  volatile uint32_t completed_tasks;
  volatile uint32_t total_failures;
  volatile uint32_t shutdown;
  volatile uint32_t started_tasks;
  volatile uint32_t running_tasks;
  volatile int policy;
};

static struct schedcmp_runtime_state g_schedcmp_runtime;

static void schedcmp_runtime_fence(void) { __sync_synchronize(); }

void schedcmp_runtime_reset(void) {
  g_schedcmp_runtime.generation = 0U;
  g_schedcmp_runtime.completed_tasks = 0U;
  g_schedcmp_runtime.total_failures = 0U;
  g_schedcmp_runtime.shutdown = 0U;
  g_schedcmp_runtime.started_tasks = 0U;
  g_schedcmp_runtime.running_tasks = 0U;
  g_schedcmp_runtime.policy = (int)SCHED_POLICY_BASELINE;
  schedcmp_runtime_fence();
}

int schedcmp_runtime_begin_phase(int policy) {
  if (policy != (int)SCHED_POLICY_BASELINE &&
      policy != (int)SCHED_POLICY_VECTOR_AWARE) {
    return -1;
  }

  g_schedcmp_runtime.completed_tasks = 0U;
  g_schedcmp_runtime.total_failures = 0U;
  g_schedcmp_runtime.policy = policy;
  schedcmp_runtime_fence();
  g_schedcmp_runtime.generation++;
  schedcmp_runtime_fence();
  return (int)g_schedcmp_runtime.generation;
}

int schedcmp_runtime_generation(void) {
  return (int)g_schedcmp_runtime.generation;
}

int schedcmp_runtime_policy(void) { return g_schedcmp_runtime.policy; }

int schedcmp_runtime_complete(int generation, int failed) {
  if (generation <= 0 ||
      generation != (int)g_schedcmp_runtime.generation) {
    return -1;
  }
  if (failed != 0) {
    __sync_fetch_and_add(&g_schedcmp_runtime.total_failures, 1U);
  }
  __sync_fetch_and_add(&g_schedcmp_runtime.completed_tasks, 1U);
  return 0;
}

int schedcmp_runtime_completed_tasks(void) {
  return (int)g_schedcmp_runtime.completed_tasks;
}

int schedcmp_runtime_total_failures(void) {
  return (int)g_schedcmp_runtime.total_failures;
}

void schedcmp_runtime_request_shutdown(void) {
  g_schedcmp_runtime.shutdown = 1U;
  schedcmp_runtime_fence();
}

int schedcmp_runtime_is_shutdown(void) {
  return g_schedcmp_runtime.shutdown != 0U;
}

void schedcmp_runtime_note_task_started(void) {
  __sync_fetch_and_add(&g_schedcmp_runtime.started_tasks, 1U);
  __sync_fetch_and_add(&g_schedcmp_runtime.running_tasks, 1U);
}

void schedcmp_runtime_note_task_stopped(void) {
  __sync_fetch_and_sub(&g_schedcmp_runtime.running_tasks, 1U);
}

int schedcmp_runtime_wait_until_stopped(void) {
  while (g_schedcmp_runtime.started_tasks != 0U &&
         g_schedcmp_runtime.running_tasks != 0U) {
    asm volatile("nop");
  }
  return 0;
}
