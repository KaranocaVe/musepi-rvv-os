#ifndef __TASK_RUNTIME_H__
#define __TASK_RUNTIME_H__

#include "os.h"

#define TASK_MID_PRIORITY 2U
#define TASK_HIGH_PRIORITY 4U

#define TASK_LOW_DELAY 360
#define TASK_MID_DELAY 280
#define TASK_HIGH_DELAY 220
#define TASK_REPORT_INTERVAL 16U
#define TASK_CMD_PRIORITY 8U
#define RVV_TEST_PRIORITY 3U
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

#ifndef TASK_USER_MODE
#define TASK_USER_MODE "shell"
#endif

#ifndef TASK_SCHED_POLICY_NAME
#define TASK_SCHED_POLICY_NAME "baseline"
#endif

enum user_mode {
  USER_MODE_SHELL = 0,
  USER_MODE_BENCHMARK = 1,
  USER_MODE_HPC_SMOKE = 2,
  USER_MODE_SCHED_COMPARE = 3,
};

#define SCHED_COMPARE_VECTOR_TASKS 9
#define SCHED_COMPARE_SCALAR_TASKS 3
#define SCHED_COMPARE_PHASES 2
#define SCHED_COMPARE_MAX_TASKS 16

extern enum sched_policy user_runtime_select_sched_policy(void);
extern enum user_mode user_runtime_select_user_mode(void);
extern void user_runtime_create_task_or_panic(task_entry_t entry,
                                              uint32_t priority,
                                              uint32_t flags);
extern void shell_start(void);

#endif // __TASK_RUNTIME_H__
