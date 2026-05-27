#include "task_runtime.h"
#include "user_api.h"

static void userprog_spawn_worker_or_panic(task_entry_t entry,
                                           uint32_t priority,
                                           uint32_t flags) {
  extern void user_program_main(void);
  reg_t entry_offset;

  entry_offset = (reg_t)entry - (reg_t)user_program_main;
  if (spawn_self_image_offset(entry_offset, "worker", priority, flags, 0, NULL) <
      0) {
    puts("hpc failed");
    proc_exit(-1);
  }
}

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

#define USER_RUNTIME_CREATE_TASK_OR_PANIC userprog_spawn_worker_or_panic
#include "hpc_service.c"
#undef USER_RUNTIME_CREATE_TASK_OR_PANIC

void user_program_main(void) {
  if (hpc_service_run() != 0) {
    puts("hpc failed");
    proc_exit(-1);
  }
}

#else

void user_program_main(void) {
  puts("hpc failed");
  proc_exit(-1);
}

#endif
