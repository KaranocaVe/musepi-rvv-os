#ifndef __USER_API_H__
#define __USER_API_H__

#include <stdnoreturn.h>

#include "os.h"
#include "types.h"

struct hpc_stats {
  uint32_t total_switches;
  uint32_t total_context_switches;
  uint32_t vector_switches;
  uint32_t vector_mixed_switches;
  uint32_t vector_affinity_hits;
  uint32_t total_vector_saves;
  uint32_t total_vector_restores;
  uint64_t scheduler_cycles;
};

struct hpc_task_stats {
  uint32_t task_id;
  uint32_t priority;
  uint32_t flags;
  uint32_t run_count;
  uint64_t run_cycles;
  uint32_t context_switches;
  uint32_t vector_saves;
  uint32_t vector_restores;
  uint32_t preemptions;
};

struct bench_run_result {
  uint64_t cycles;
  struct hpc_stats stats;
};

struct bench_series_result {
  struct bench_run_result best;
  struct bench_run_result median;
  struct bench_run_result worst;
};

typedef void (*hpc_parallel_kernel_t)(int worker_id, int begin, int end,
                                      void *arg);
typedef int (*hpc_bench_hook_t)(void *arg);

extern int gethid(unsigned int *hid);
extern int getpid(void);
extern int getppid(void);
extern int write(int fd, const char *buf, unsigned int count);
extern int read(int fd, char *buf, unsigned int count);
extern int open(const char *path, int flags);
extern int close(int fd);
extern int lseek(int fd, int offset, int whence);
extern int mkdir(const char *path);
extern int unlink(const char *path);
extern int chdir(const char *path);
extern int getcwd(char *buf, unsigned int cap);
extern int readdir(int fd, struct dirent *out);
extern int stat(const char *path, struct stat *out);
extern int spawn(const char *prog, int argc, const char *const argv[]);
extern int spawn_self_image_offset(long entry_offset, const char *name,
                                   unsigned int priority, unsigned int flags,
                                   int argc, const char *const argv[]);
extern noreturn void proc_exit(int status);
extern int waitpid(int pid, int *status);
extern int kill(int pid);
extern int ps(struct proc_info *buf, int max_count);
extern int proc_argc(void);
extern int proc_getarg(int index, char *buf, unsigned int cap);
extern int yield(void);
extern uint64_t getcycle(void);
extern int wait_u32(volatile uint32_t *addr, uint32_t expected);
extern int wake_u32(volatile uint32_t *addr, int max_count);
extern int stats_reset(void);
extern int stats_dump(void);
extern int hpc_set_policy(int policy);
extern int hpc_get_policy(void);
extern int hpc_get_stats(struct hpc_stats *stats);
extern int hpc_get_task_stats(int task_id, struct hpc_task_stats *stats);
extern int prof_reset_user(void);
extern int prof_dump_user(int verbose_trace);
extern int hpc_parallel_for(int begin, int end, int grain,
                            hpc_parallel_kernel_t kernel, void *arg);
extern int hpc_barrier(void);
extern int hpc_reduce_sum_i32(const int *partials, int partial_count,
                              int *result);
extern int hpc_runtime_set_worker_count(int worker_count);
extern int hpc_runtime_worker_count(void);
extern int hpc_runtime_wait_until_ready(void);
extern void hpc_runtime_reset(void);
extern void hpc_runtime_request_shutdown(void);
extern void hpc_worker_loop(int worker_id);
extern int hpc_bench_run_series(struct bench_series_result *series,
                                hpc_bench_hook_t prepare, hpc_bench_hook_t run,
                                hpc_bench_hook_t validate, void *arg);
extern int hpc_speedup_milli(uint64_t baseline_cycles,
                             uint64_t candidate_cycles);
extern uint64_t user_cycle_now(void);
extern void user_emit_kv_int(const char *key, int value);
extern void user_emit_kv_u64(const char *key, uint64_t value);
extern void user_emit_benchmark_contract_line(
    const char *kernel, const char *variant, uint64_t cycles,
    uint32_t context_switches, uint32_t vector_saves, uint32_t vector_restores,
    uint64_t scheduler_cycles, const char *result);
extern void
user_emit_bench_samples_line(const char *kernel, const char *variant,
                             const struct bench_series_result *series);
extern void user_emit_bench_summary_line(const char *kernel, int length,
                                         uint64_t scalar_cycles,
                                         uint64_t rvv_cycles,
                                         uint64_t parallel_cycles);
extern void user_emit_benchmark_table_line(const char *kernel,
                                           uint64_t scalar_cycles,
                                           uint64_t rvv_cycles,
                                           uint64_t parallel_cycles);
extern void user_emit_task_stats_line(const char *label,
                                      const struct hpc_task_stats *stats);
extern void user_emit_stats_contract_probe(const char *label);
extern int printf(const char *fmt, ...);
extern int scanf(const char *fmt, ...);
extern int puts(const char *s);
extern int read_line(const char *prompt, char *buf, unsigned int cap);
extern int console_edit(int op, const char *buf, unsigned int len);

#endif // __USER_API_H__
