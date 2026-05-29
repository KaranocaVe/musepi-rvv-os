#ifndef __OS_H__
#define __OS_H__

#include <stdarg.h>
#include <stddef.h>

#include "platform.h"
#include "prog_image.h"
#include "riscv.h"
#include "types.h"

static inline void util_zero(void *ptr, size_t size) {
  uint8_t *bytes = (uint8_t *)ptr;

  if (ptr == NULL) {
    return;
  }
  for (size_t i = 0; i < size; i++) {
    bytes[i] = 0;
  }
}

static inline int util_str_eq(const char *lhs, const char *rhs) {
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

static inline int util_str_len(const char *s) {
  int len = 0;

  if (s == NULL) {
    return 0;
  }
  while (s[len] != '\0') {
    len++;
  }
  return len;
}

static inline int util_parse_int(const char *s) {
  int sign = 1;
  int value = 0;
  int i = 0;

  if (s == NULL) {
    return 0;
  }
  if (s[0] == '-') {
    sign = -1;
    i++;
  } else if (s[0] == '+') {
    i++;
  }
  while (s[i] >= '0' && s[i] <= '9') {
    value = value * 10 + (int)(s[i] - '0');
    i++;
  }
  return value * sign;
}

// 串口与控制台输出。uart_read() 面向 read 系统调用，不绕过接收缓冲。
extern int uart_putc(char ch);
extern void uart_puts(const char *s);
extern int uart_getc(void);
extern int uart_read(char *buf, uint32_t count);
extern int uart_putc_raw(char ch);
extern void uart_puts_raw(const char *s);
extern void console_init(void);
extern void console_acquire(void);
extern void console_release(void);
extern int console_write(const char *buf, uint32_t count);
extern int console_write_locked(const char *buf, uint32_t count);
extern void console_edit_begin(const char *prompt);
extern void console_edit_update(const char *buf, uint32_t len);
extern void console_edit_commit(void);
extern void console_edit_abort(void);
extern void console_edit_clear_screen(void);
extern reg_t boot_hartid(void);
extern volatile uint32_t g_boot_claim;
extern volatile uint32_t g_boot_release_flag;
extern uint8_t g_kernel_trap_stacks[MAXNUM_CPU][4096];
extern reg_t g_last_switch_target[MAXNUM_CPU];
#ifdef CONFIG_RVV
struct context;
extern struct context *g_rvv_live_context[MAXNUM_CPU];
extern struct context *g_rvv_switch_save_context[MAXNUM_CPU];
extern reg_t g_rvv_switch_restore_needed[MAXNUM_CPU];
extern reg_t g_rvv_vlenb;
extern reg_t g_rvv_context_bytes;
#endif

// 教学内核的轻量格式化输出，内核侧统一使用 kprintf。
extern int vsnprintf(char *out, size_t capacity, const char *fmt, va_list args);
extern int kprintf(const char *fmt, ...);
extern void panic(const char *message);

// 按字节粒度分配的内核堆。
extern void *kmalloc(size_t size);
extern void kfree(void *p);
extern void kmalloc_fragmentation_test(void);

// 任务管理。
typedef void (*task_entry_t)(void);
typedef void (*task_pc_entry_t)(void);

#define MAX_TASKS 16
#define PROC_MAX_ARGS 8
#define PROC_ARG_BYTES 128
#define PROC_NAME_MAX 16
#define PROC_MAX_FDS 16
#define MEMFS_MAX_INODES 128
#define MEMFS_NAME_MAX 27
#define MEMFS_PATH_MAX 128
// memfs 现在同时承载小型数据文件和内嵌用户程序镜像，单文件上限需要覆盖
// 可执行镜像体积，而不仅是演示用文本文件。
#define MEMFS_FILE_MAX_SIZE 32768

enum proc_state {
  PROC_STATE_UNUSED = 0,
  PROC_STATE_READY = 1,
  PROC_STATE_RUNNING = 2,
  PROC_STATE_BLOCKED = 3,
  PROC_STATE_ZOMBIE = 4,
};

enum proc_fd_type {
  PROC_FD_NONE = 0,
  PROC_FD_STDIN = 1,
  PROC_FD_STDOUT = 2,
  PROC_FD_STDERR = 3,
  PROC_FD_MEMFS = 4,
  PROC_FD_RESERVED = 5,
};

enum memfs_inode_type {
  MEMFS_TYPE_FILE = 1,
  MEMFS_TYPE_DIR = 2,
};

enum open_flags {
  O_RDONLY = 0,
  O_WRONLY = 1,
  O_RDWR = 2,
  O_CREATE = 0x100,
  O_TRUNC = 0x200,
};

enum seek_whence {
  SEEK_SET = 0,
  SEEK_CUR = 1,
  SEEK_END = 2,
};

struct stat {
  int type;
  int size;
};

struct dirent {
  int type;
  char name[MEMFS_NAME_MAX + 1];
};

struct proc_info {
  int pid;
  int ppid;
  int state;
  int priority;
  uint32_t flags;
  int exit_status;
  char name[PROC_NAME_MAX];
};

// 标记前台任务。只有前台任务可以通过 read 系统调用消费键盘输入。
#define TASK_FLAG_FOREGROUND 1U
// 只有显式声明的 vector 任务才允许在用户态持有 VS!=Off 的向量上下文。
#define TASK_FLAG_VECTOR 2U
#define TASK_FLAG_COMPUTE_BOUND 4U
#define TASK_FLAG_MEMORY_BOUND 8U

enum sched_policy {
  SCHED_POLICY_BASELINE = 0,
  SCHED_POLICY_VECTOR_AWARE = 1,
};

struct task_stats {
  uint64_t run_cycles;
  uint32_t context_switches;
  uint32_t vector_saves;
  uint32_t vector_restores;
  uint32_t preemptions;
};

struct sched_task_snapshot {
  uint32_t task_id;
  uint32_t priority;
  uint32_t flags;
  uint32_t run_count;
  struct task_stats stats;
};

struct scheduler_stats {
  uint32_t total_switches;
  uint32_t vector_switches;
  uint32_t vector_mixed_switches;
  uint32_t vector_affinity_hits;
  uint64_t scheduler_cycles;
};

#include "context_layout.h"

// trap_vector/switch_to 按此布局保存和恢复寄存器。
// gp/tp、pc、status 和 rvv_area 都属于接口契约，调整字段顺序必须同步 entry.S。
// RVV 状态本身不再内嵌进 context，而是由 rvv_area 指向运行时按 vlenb
// 分配的保存区，从而兼容不同实现的 VLEN。
struct context {
  reg_t ra;
  reg_t sp;
  reg_t gp;
  reg_t tp;
  reg_t t0;
  reg_t t1;
  reg_t t2;
  reg_t s0;
  reg_t s1;
  reg_t a0;
  reg_t a1;
  reg_t a2;
  reg_t a3;
  reg_t a4;
  reg_t a5;
  reg_t a6;
  reg_t a7;
  reg_t s2;
  reg_t s3;
  reg_t s4;
  reg_t s5;
  reg_t s6;
  reg_t s7;
  reg_t s8;
  reg_t s9;
  reg_t s10;
  reg_t s11;
  reg_t t3;
  reg_t t4;
  reg_t t5;
  reg_t t6;
  reg_t pc;
  reg_t status;
  reg_t rvv_area;
};

_Static_assert(sizeof(struct context) == CONTEXT_SIZE_BYTES,
               "context layout drifted");

extern void sched_init(void);
extern void sched_init_hart(void);
extern void sched_start(void);
extern int sched_can_preempt(void);
extern int sched_set_policy(enum sched_policy policy);
extern enum sched_policy sched_get_policy(void);
extern const char *sched_policy_name(enum sched_policy policy);
extern void sched_reset_stats(void);
extern int sched_dump_stats(void);
extern void sched_get_scheduler_stats(struct scheduler_stats *stats);
extern int sched_get_task_stats(int task_id, struct task_stats *stats);
extern int sched_get_task_snapshot(int task_id,
                                   struct sched_task_snapshot *snapshot);
extern int sched_current_task_index(void);
extern int sched_task_state(int task_index);
extern int sched_task_priority(int task_index);
extern uint32_t sched_task_flags(int task_index);
extern void sched_note_user_code_loaded(void);
extern void sched_lock(void);
extern void sched_unlock(void);
extern int sched_current_task_index_locked(void);
extern int sched_task_state_locked(int task_index);
extern int sched_task_priority_locked(int task_index);
extern uint32_t sched_task_flags_locked(int task_index);
extern int sched_task_active_on_any_hart_locked(int task_index);
extern int sched_set_task_state(int task_index, int state);
extern int sched_set_task_state_locked(int task_index, int state);
extern int sched_wake_task(int task_index);
extern int sched_wake_task_locked(int task_index);
extern int sched_reap_task(int task_index);
extern int sched_reap_task_locked(int task_index);
extern int sched_resume_blocked_syscall_locked(int task_index, reg_t retval);
extern void schedule(void);
#ifdef CONFIG_RVV
extern int sched_rvv_context_enabled(void);
extern void sched_rvv_init(void);
extern void sched_rvv_init_hart(void);
extern void sched_note_vector_save(struct context *context);
extern void sched_note_vector_restore(struct context *context);
extern int sched_rvv_context_corruption_mode(void);
#endif
extern int task_create(task_entry_t entry, uint32_t priority);
extern int task_create_with_flags(task_entry_t entry, uint32_t priority,
                                  uint32_t flags);
extern int task_create_slot_with_flags_suspended(task_entry_t entry,
                                                 uint32_t priority,
                                                 uint32_t flags);
extern int task_create_slot_with_flags(task_entry_t entry, uint32_t priority,
                                       uint32_t flags);
extern int task_create_slot_from_pc_suspended(reg_t entry_pc, uint32_t priority,
                                              uint32_t flags);
extern int task_create_slot_from_pc(reg_t entry_pc, uint32_t priority,
                                    uint32_t flags);
extern int task_current_is_foreground(void);
extern void task_yield(void);
extern void task_delay(volatile int count);

// 进程与调度联动。
extern void proc_init(void);
extern void proc_init_hart(void);
extern int proc_spawn_init_task(task_entry_t entry, const char *name,
                                uint32_t priority, uint32_t flags, int argc,
                                const char *const argv[]);
extern int proc_spawn(task_entry_t entry, const char *name, uint32_t priority,
                      uint32_t flags, int parent_pid, int argc,
                      const char *const argv[]);
extern int proc_spawn_image(const char *path, const char *name,
                            uint32_t priority, uint32_t flags, int parent_pid,
                            int argc, const char *const argv[],
                            const uint8_t *symtab, uint32_t symtab_size);
extern int proc_spawn_init_image(const char *path, const char *name,
                                 uint32_t priority, uint32_t flags, int argc,
                                 const char *const argv[]);
extern int proc_spawn_shared_current_image_offset(
    long entry_offset, const char *name, uint32_t priority, uint32_t flags,
    int parent_pid, int argc, const char *const argv[]);
extern int proc_prepare_schedule(int hart, int previous_task_index);
extern void proc_on_task_exit(int task_index, int exit_status);
extern int proc_current_pid(void);
extern int proc_current_ppid(void);
extern int proc_current_task_index(void);
extern int proc_current_is_foreground(void);
extern int proc_current_argc(void);
extern int proc_current_getarg(int index, char *buf, uint32_t cap);
extern int proc_find_symbol_for_pc(reg_t pc, char *name, uint32_t cap,
                                   reg_t *symbol_pc, uint32_t *symbol_size,
                                   int *pid_out, const char **prog_out);
extern int proc_pid_for_task_locked(int task_index);
extern int proc_waitpid(int pid, int *status);
extern int proc_kill(int pid);
extern void proc_exit_current(int status);
extern int proc_list(struct proc_info *buf, int max_count);
extern int proc_wait_u32(volatile uint32_t *addr, uint32_t expected);
extern int proc_wake_u32(volatile uint32_t *addr, int max_count);
extern int proc_fd_read(int fd, char *buf, uint32_t count);
extern int proc_fd_write(int fd, const char *buf, uint32_t count);
extern int proc_fd_open(const char *path, int flags);
extern int proc_fd_close(int fd);
extern int proc_fd_lseek(int fd, int offset, int whence);
extern int proc_fd_readdir(int fd, struct dirent *out);
extern int proc_chdir(const char *path);
extern int proc_getcwd(char *buf, uint32_t cap);
extern void proc_notify_stdin_ready(void);
extern int proc_try_exit_killed_current(void);

// 供调度器和系统调用层使用的进程/任务查询。调用方负责持有 sched lock。
extern void proc_maybe_reap_killed_locked(int task_index);
extern int proc_task_cwd_locked(int task_index);

// 内存文件系统。
extern void memfs_init(void);
extern int memfs_open_at(int cwd_inode, const char *path, int flags);
extern int memfs_lookup_at(int cwd_inode, const char *path);
extern int memfs_create_file_at(int cwd_inode, const char *path);
extern int memfs_truncate_inode(int inode_index);
extern int memfs_mkdir_at(int cwd_inode, const char *path);
extern int memfs_unlink_at(int cwd_inode, const char *path);
extern int memfs_chdir_at(int cwd_inode, const char *path, int *out_inode);
extern int memfs_stat_at(int cwd_inode, const char *path, struct stat *out);
extern int memfs_stat_inode(int inode_index, struct stat *out);
extern int memfs_format_path(int cwd_inode, char *buf, uint32_t cap);
extern int memfs_file_read(int inode_index, int *offset, char *buf,
                           uint32_t count);
extern int memfs_file_write(int inode_index, int *offset, const char *buf,
                            uint32_t count, int truncate_on_first_write);
extern int memfs_dir_readdir(int inode_index, int *offset, struct dirent *out);
extern int memfs_is_dir(int inode_index);
extern int memfs_write_file_at(int cwd_inode, const char *path, const void *buf,
                               uint32_t count);

// 用户态程序镜像与运行时注册。
extern int user_spawn_program(const char *prog, int argc,
                              const char *const argv[]);
extern int user_program_create_images(void);
extern int user_program_lookup_symtab(const char *path,
                                      const uint8_t **symtab_out,
                                      uint32_t *size_out,
                                      const char **name_out);
extern void user_program_runtime_yield(void);
extern void user_program_busy_delay(int rounds);
extern int hpc_runtime_wait_until_stopped(void);
extern void schedcmp_runtime_reset(void);
extern int schedcmp_runtime_begin_phase(int policy);
extern int schedcmp_runtime_generation(void);
extern int schedcmp_runtime_policy(void);
extern int schedcmp_runtime_complete(int generation, int failed);
extern int schedcmp_runtime_completed_tasks(void);
extern int schedcmp_runtime_total_failures(void);
extern void schedcmp_runtime_request_shutdown(void);
extern int schedcmp_runtime_is_shutdown(void);
extern void schedcmp_runtime_note_task_started(void);
extern void schedcmp_runtime_note_task_stopped(void);
extern int schedcmp_runtime_wait_until_stopped(void);

// 陷入与异常。
extern void trap_init(void);
extern void trap_test(void);
extern void timer_init(void);
extern void timer_handler(void);
extern void do_syscall(struct context *cxt);
extern void prof_init(void);
extern void prof_init_hart(void);
extern void prof_reset(void);
extern int prof_dump(int verbose_trace);
extern void prof_note_sched_reason(uint32_t reason);
extern void prof_note_timer_sample(reg_t pc);
extern void prof_note_schedule_event(int previous_task, int next_task,
                                     int prev_pid, int next_pid, reg_t next_pc);

// 软件定时器。
struct timer {
  void (*func)(void *arg);
  void *arg;
  uint32_t timeout_tick;
  uint32_t period_ticks;
};
extern struct timer *timer_create(void (*handler)(void *arg), void *arg,
                                  uint32_t timeout);
extern struct timer *timer_create_periodic(void (*handler)(void *arg),
                                           void *arg, uint32_t period);
extern void timer_delete(struct timer *timer);
extern uint32_t timer_tick_count(void);

// 自旋锁。
struct spinlock {
  volatile uint32_t locked;
  uint32_t irq_enabled;
  reg_t owner_hart;
};
extern void spinlock_init(struct spinlock *lock);
extern void spin_lock(struct spinlock *lock);
extern void spin_unlock(struct spinlock *lock);

// 外部中断与 UART 输入。
extern void plic_init(void);
extern int plic_claim(void);
extern void plic_complete(int irq);

#endif // __OS_H__
