#include "task_runtime.h"
#include "user_api.h"

static int userprog_spawn_worker_or_panic(task_entry_t entry, uint32_t priority,
                                          uint32_t flags) {
  extern void _start(void);
  long entry_offset;
  int pid;

  entry_offset = (long)((ptr_t)entry - (ptr_t)_start);
  pid = spawn_self_image_offset(entry_offset, "worker", priority, flags, 0,
                                NULL);
  if (pid < 0) {
    puts("schedcmp failed");
    proc_exit(-1);
  }
  return pid;
}

#ifdef CONFIG_RVV

extern reg_t rvv_probe_expected_lane1(int fill_value);
extern reg_t rvv_probe_expected_lane2(int fill_value);
extern reg_t rvv_probe_expected_lane3(int fill_value);
extern void rvv_probe_seed_registers(int fill_value);
extern int rvv_probe_validate_registers(int fill_value);

#define USER_RUNTIME_CREATE_TASK_OR_PANIC userprog_spawn_worker_or_panic
#include "schedcmp_service.c"
#undef USER_RUNTIME_CREATE_TASK_OR_PANIC

void user_program_main(void) {
  if (sched_compare_service_run() != 0) {
    puts("schedcmp failed");
    proc_exit(-1);
  }
}

#else

void user_program_main(void) {
  puts("schedcmp failed");
  proc_exit(-1);
}

#endif
