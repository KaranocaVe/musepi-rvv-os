#include "task_runtime.h"

static const char *rvv_status(void) {
#ifdef CONFIG_RVV
  return "on";
#else
  return "off";
#endif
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

static const char *mode_name(enum user_mode mode) {
  if (mode == USER_MODE_SHELL) {
    return "shell";
  }
  if (mode == USER_MODE_HPC_SMOKE) {
    return "hpc";
  }
  if (mode == USER_MODE_SCHED_COMPARE) {
    return "sched-compare";
  }
  return "benchmark";
}

enum sched_policy user_runtime_select_sched_policy(void) {
  if (str_eq(TASK_SCHED_POLICY_NAME, "vector-aware")) {
    return SCHED_POLICY_VECTOR_AWARE;
  }

  return SCHED_POLICY_BASELINE;
}

enum user_mode user_runtime_select_user_mode(void) {
  if (str_eq(TASK_USER_MODE, "shell") || str_eq(TASK_USER_MODE, "legacy") ||
      str_eq(TASK_USER_MODE, "interactive")) {
    return USER_MODE_SHELL;
  }
  if (str_eq(TASK_USER_MODE, "hpc")) {
    return USER_MODE_HPC_SMOKE;
  }
  if (str_eq(TASK_USER_MODE, "sched-compare")) {
    return USER_MODE_SCHED_COMPARE;
  }

  return USER_MODE_BENCHMARK;
}

static enum user_mode normalize_mode(enum user_mode mode) {
#ifndef CONFIG_RVV
  if (mode == USER_MODE_HPC_SMOKE || mode == USER_MODE_SCHED_COMPARE) {
    return USER_MODE_BENCHMARK;
  }
#endif
  return mode;
}

static void emit_ready_banner(enum user_mode mode) {
  kprintf("firstos-rvv ready profile=%s harts=%d rvv=%s mode=%s policy=%s\n",
          TASK_PROFILE_NAME, (int)PLATFORM_ACTIVE_HARTS, rvv_status(),
          mode_name(mode), sched_policy_name(user_runtime_select_sched_policy()));
}

static void emit_mode_armed(enum user_mode mode) {
  if (mode == USER_MODE_SHELL) {
    kprintf("shell armed profile=%s mode=shell prompt=on memfs=on\n",
            TASK_PROFILE_NAME);
    return;
  }
#ifdef CONFIG_RVV
  if (mode == USER_MODE_HPC_SMOKE) {
    kprintf("hpc bench armed profile=%s mode=hpc workers=%d worker_prio=%d launcher_prio=%d timers=off\n",
            TASK_PROFILE_NAME, HPC_SMOKE_WORKERS, HPC_WORKER_PRIORITY,
            HPC_LAUNCHER_PRIORITY);
    return;
  }
  if (mode == USER_MODE_SCHED_COMPARE) {
    kprintf("sched compare armed profile=%s mode=sched-compare vector_tasks=%d scalar_tasks=%d phases=%d timers=off\n",
            TASK_PROFILE_NAME, 9, 3, 2);
    return;
  }
#endif

  kprintf("benchmark armed profile=%s mode=benchmark program=/bin/bench\n",
          TASK_PROFILE_NAME);
}

void user_runtime_create_task_or_panic(task_entry_t entry, uint32_t priority,
                                       uint32_t flags) {
  if (task_create_with_flags(entry, priority, flags) != 0) {
    panic("task_create failed");
  }
}

void os_main(void) {
  enum user_mode mode = normalize_mode(user_runtime_select_user_mode());
  enum sched_policy policy = user_runtime_select_sched_policy();
  uint32_t spawn_flags = 0U;
  uint32_t spawn_priority = TASK_CMD_PRIORITY;
  const char *spawn_path = NULL;
  const char *spawn_name = NULL;

  memfs_init();
  if (user_program_create_images() != 0) {
    panic("user program images");
  }
  if (sched_set_policy(policy) != 0) {
    panic("sched_set_policy failed");
  }

  emit_ready_banner(mode);
  if (mode == USER_MODE_SHELL) {
    shell_start();
  } else {
    if (mode == USER_MODE_BENCHMARK) {
      spawn_path = "/bin/bench";
      spawn_name = "bench";
      spawn_priority = TASK_CMD_PRIORITY;
#ifdef CONFIG_RVV
    } else if (mode == USER_MODE_HPC_SMOKE) {
      spawn_path = "/bin/hpc";
      spawn_name = "hpc";
      spawn_priority = HPC_LAUNCHER_PRIORITY;
      spawn_flags = TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR;
    } else if (mode == USER_MODE_SCHED_COMPARE) {
      spawn_path = "/bin/schedcmp";
      spawn_name = "schedcmp";
      spawn_priority = TASK_HIGH_PRIORITY;
#endif
    } else {
      panic("unsupported user mode");
    }

    if (proc_spawn_image(spawn_path, spawn_name, spawn_priority, spawn_flags, 0,
                         0, NULL) < 0) {
      panic("spawn mode program");
    }
  }
  emit_mode_armed(mode);
}
