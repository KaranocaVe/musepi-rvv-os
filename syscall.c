#include "syscall.h"
#include "os.h"
#include "user_api.h"

#define SYS_WRITE_MAX 1024U
#define SYS_READ_MAX 1024U

enum console_edit_op {
  CONSOLE_EDIT_BEGIN = 1,
  CONSOLE_EDIT_UPDATE = 2,
  CONSOLE_EDIT_COMMIT = 3,
  CONSOLE_EDIT_ABORT = 4,
  CONSOLE_EDIT_CLEAR_SCREEN = 5,
};

// 将当前 hart id 写入用户提供的指针，成功返回 0。
static int sys_gethid(unsigned int *ptr_hid) {
  if (ptr_hid == NULL) {
    return -1;
  }

  *ptr_hid = (unsigned int)r_tp();
  return 0;
}

static int sys_getpid(void) {
  return proc_current_pid();
}

static int sys_getppid(void) {
  return proc_current_ppid();
}

// 将用户缓冲区内容写到目标 fd。
static int sys_write(int fd, const char *buf, uint32_t count) {
  if (buf == NULL) {
    return -1;
  }
  if (count > SYS_WRITE_MAX) {
    count = SYS_WRITE_MAX;
  }
  return proc_fd_write(fd, buf, count);
}

// 从目标 fd 读取数据。
static int sys_read(int fd, char *buf, uint32_t count) {
  if (buf == NULL) {
    return -1;
  }
  if (count > SYS_READ_MAX) {
    count = SYS_READ_MAX;
  }
  return proc_fd_read(fd, buf, count);
}

// 读取 cycle 计数器，供用户态做性能计时。
static uint64_t sys_getcycle(void) {
  uint64_t cycle;

  asm volatile("rdcycle %0" : "=r"(cycle));
  return cycle;
}

// 统计 reset/dump 的 ABI 先预留，后续任务再接入真实实现。
static int sys_stats_reset(void) {
  sched_reset_stats();
  return 0;
}

static int sys_stats_dump(void) {
  return sched_dump_stats();
}

static int sys_sched_set_policy(int policy) {
  if (policy != (int)SCHED_POLICY_BASELINE &&
      policy != (int)SCHED_POLICY_VECTOR_AWARE) {
    return -1;
  }

  return sched_set_policy((enum sched_policy)policy);
}

static int sys_sched_get_policy(void) {
  return (int)sched_get_policy();
}

static int sys_sched_get_stats(struct hpc_stats *stats) {
  struct scheduler_stats kernel_stats;
  uint32_t total_context_switches = 0U;
  uint32_t total_vector_saves = 0U;
  uint32_t total_vector_restores = 0U;

  if (stats == NULL) {
    return -1;
  }

  sched_get_scheduler_stats(&kernel_stats);
  for (int task_id = 0;; task_id++) {
    struct task_stats task_stats;

    if (sched_get_task_stats(task_id, &task_stats) != 0) {
      break;
    }
    total_context_switches += task_stats.context_switches;
    total_vector_saves += task_stats.vector_saves;
    total_vector_restores += task_stats.vector_restores;
  }
  stats->total_switches = kernel_stats.total_switches;
  stats->total_context_switches = total_context_switches;
  stats->vector_switches = kernel_stats.vector_switches;
  stats->vector_mixed_switches = kernel_stats.vector_mixed_switches;
  stats->vector_affinity_hits = kernel_stats.vector_affinity_hits;
  stats->total_vector_saves = total_vector_saves;
  stats->total_vector_restores = total_vector_restores;
  stats->scheduler_cycles = kernel_stats.scheduler_cycles;
  return 0;
}

static int sys_sched_get_task_stats(int task_id, struct hpc_task_stats *stats) {
  struct sched_task_snapshot snapshot;

  if (stats == NULL) {
    return -1;
  }

  if (sched_get_task_snapshot(task_id, &snapshot) != 0) {
    return -1;
  }

  stats->task_id = snapshot.task_id;
  stats->priority = snapshot.priority;
  stats->flags = snapshot.flags;
  stats->run_count = snapshot.run_count;
  stats->run_cycles = snapshot.stats.run_cycles;
  stats->context_switches = snapshot.stats.context_switches;
  stats->vector_saves = snapshot.stats.vector_saves;
  stats->vector_restores = snapshot.stats.vector_restores;
  stats->preemptions = snapshot.stats.preemptions;
  return 0;
}

static int sys_open(const char *path, int flags) {
  return proc_fd_open(path, flags);
}

static int sys_close(int fd) {
  return proc_fd_close(fd);
}

static int sys_lseek(int fd, int offset, int whence) {
  return proc_fd_lseek(fd, offset, whence);
}

static int sys_mkdir(const char *path) {
  int task = sched_current_task_index();
  int cwd = 0;

  sched_lock();
  if (task >= 0) {
    cwd = proc_task_cwd_locked(task);
  }
  sched_unlock();

  return memfs_mkdir_at(cwd, path);
}

static int sys_unlink(const char *path) {
  int task = sched_current_task_index();
  int cwd = 0;

  sched_lock();
  if (task >= 0) {
    cwd = proc_task_cwd_locked(task);
  }
  sched_unlock();

  return memfs_unlink_at(cwd, path);
}

static int sys_chdir(const char *path) {
  return proc_chdir(path);
}

static int sys_getcwd(char *buf, uint32_t cap) {
  return proc_getcwd(buf, cap);
}

static int sys_readdir(int fd, struct dirent *out) {
  return proc_fd_readdir(fd, out);
}

static int sys_stat(const char *path, struct stat *out) {
  int task = sched_current_task_index();
  int cwd = 0;

  sched_lock();
  if (task >= 0) {
    cwd = proc_task_cwd_locked(task);
  }
  sched_unlock();

  return memfs_stat_at(cwd, path, out);
}

static int sys_spawn(const char *prog, int argc, const char *const argv[]) {
  return user_spawn_program(prog, argc, argv);
}

static int sys_spawn_self_image_offset(long entry_offset, const char *name,
                                       uint32_t priority, uint32_t flags,
                                       int argc, const char *const argv[]) {
  int parent_pid = proc_current_pid();

  return proc_spawn_shared_current_image_offset(entry_offset, name, priority,
                                                flags, parent_pid, argc, argv);
}

static int sys_exit(int status) {
  proc_exit_current(status);
  return 0;
}

static int sys_waitpid(int pid, int *status) {
  return proc_waitpid(pid, status);
}

static int sys_kill(int pid) {
  return proc_kill(pid);
}

static int sys_ps(struct proc_info *buf, int max_count) {
  return proc_list(buf, max_count);
}

static int sys_proc_argc(void) {
  return proc_current_argc();
}

static int sys_proc_getarg(int index, char *buf, uint32_t cap) {
  return proc_current_getarg(index, buf, cap);
}

static int sys_prof_reset(void) {
  prof_reset();
  return 0;
}

static int sys_prof_dump(int verbose_trace) {
  return prof_dump(verbose_trace);
}

static int sys_yield(void) {
  task_yield();
  return 0;
}

static int sys_console_edit(int op, const char *buf, uint32_t len) {
  switch (op) {
  case CONSOLE_EDIT_BEGIN:
    console_edit_begin(buf != NULL ? buf : "");
    return 0;
  case CONSOLE_EDIT_UPDATE:
    console_edit_update(buf, len);
    return 0;
  case CONSOLE_EDIT_COMMIT:
    console_edit_commit();
    return 0;
  case CONSOLE_EDIT_ABORT:
    console_edit_abort();
    return 0;
  case CONSOLE_EDIT_CLEAR_SCREEN:
    console_edit_clear_screen();
    return 0;
  default:
    return -1;
  }
}

static int sys_wait_u32(volatile uint32_t *addr, uint32_t expected) {
  return proc_wait_u32(addr, expected);
}

static int sys_wake_u32(volatile uint32_t *addr, int max_count) {
  return proc_wake_u32(addr, max_count);
}

// 根据保存在上下文中的系统调用号分发，并把返回值写回 a0。
void do_syscall(struct context *cxt) {
  uint32_t syscall_num;

  if (cxt == NULL) {
    panic("do_syscall null context");
  }

  // usys.S 使用 a7 传系统调用号，a0/a1 传参数，返回值写回 a0。
  syscall_num = cxt->a7;
  switch (syscall_num) {
  case SYS_gethid:
    cxt->a0 = (reg_t)sys_gethid((unsigned int *)cxt->a0);
    break;
  case SYS_getpid:
    cxt->a0 = (reg_t)sys_getpid();
    break;
  case SYS_getppid:
    cxt->a0 = (reg_t)sys_getppid();
    break;
  case SYS_write:
    cxt->a0 = (reg_t)sys_write((int)cxt->a0, (const char *)cxt->a1, cxt->a2);
    break;
  case SYS_read:
    cxt->a0 = (reg_t)sys_read((int)cxt->a0, (char *)cxt->a1, cxt->a2);
    break;
  case SYS_getcycle:
    cxt->a0 = (reg_t)sys_getcycle();
    break;
  case SYS_stats_reset:
    cxt->a0 = (reg_t)sys_stats_reset();
    break;
  case SYS_stats_dump:
    cxt->a0 = (reg_t)sys_stats_dump();
    break;
  case SYS_sched_set_policy:
    cxt->a0 = (reg_t)sys_sched_set_policy((int)cxt->a0);
    break;
  case SYS_sched_get_stats:
    cxt->a0 = (reg_t)sys_sched_get_stats((struct hpc_stats *)cxt->a0);
    break;
  case SYS_sched_get_policy:
    cxt->a0 = (reg_t)sys_sched_get_policy();
    break;
  case SYS_sched_get_task_stats:
    cxt->a0 = (reg_t)sys_sched_get_task_stats((int)cxt->a0,
                                              (struct hpc_task_stats *)cxt->a1);
    break;
  case SYS_open:
    cxt->a0 = (reg_t)sys_open((const char *)cxt->a0, (int)cxt->a1);
    break;
  case SYS_close:
    cxt->a0 = (reg_t)sys_close((int)cxt->a0);
    break;
  case SYS_lseek:
    cxt->a0 = (reg_t)sys_lseek((int)cxt->a0, (int)cxt->a1, (int)cxt->a2);
    break;
  case SYS_mkdir:
    cxt->a0 = (reg_t)sys_mkdir((const char *)cxt->a0);
    break;
  case SYS_unlink:
    cxt->a0 = (reg_t)sys_unlink((const char *)cxt->a0);
    break;
  case SYS_chdir:
    cxt->a0 = (reg_t)sys_chdir((const char *)cxt->a0);
    break;
  case SYS_getcwd:
    cxt->a0 = (reg_t)sys_getcwd((char *)cxt->a0, (uint32_t)cxt->a1);
    break;
  case SYS_readdir:
    cxt->a0 = (reg_t)sys_readdir((int)cxt->a0, (struct dirent *)cxt->a1);
    break;
  case SYS_stat:
    cxt->a0 = (reg_t)sys_stat((const char *)cxt->a0, (struct stat *)cxt->a1);
    break;
  case SYS_spawn:
    cxt->a0 = (reg_t)sys_spawn((const char *)cxt->a0, (int)cxt->a1,
                               (const char *const *)cxt->a2);
    break;
  case SYS_spawn_self_image_offset:
    cxt->a0 = (reg_t)sys_spawn_self_image_offset(
        cxt->a0, (const char *)cxt->a1, (uint32_t)cxt->a2, (uint32_t)cxt->a3,
        (int)cxt->a4, (const char *const *)cxt->a5);
    break;
  case SYS_exit:
    cxt->a0 = (reg_t)sys_exit((int)cxt->a0);
    break;
  case SYS_waitpid:
    cxt->a0 = (reg_t)sys_waitpid((int)cxt->a0, (int *)cxt->a1);
    break;
  case SYS_kill:
    cxt->a0 = (reg_t)sys_kill((int)cxt->a0);
    break;
  case SYS_ps:
    cxt->a0 = (reg_t)sys_ps((struct proc_info *)cxt->a0, (int)cxt->a1);
    break;
  case SYS_proc_argc:
    cxt->a0 = (reg_t)sys_proc_argc();
    break;
  case SYS_proc_getarg:
    cxt->a0 = (reg_t)sys_proc_getarg((int)cxt->a0, (char *)cxt->a1,
                                     (uint32_t)cxt->a2);
    break;
  case SYS_prof_reset:
    cxt->a0 = (reg_t)sys_prof_reset();
    break;
  case SYS_prof_dump:
    cxt->a0 = (reg_t)sys_prof_dump((int)cxt->a0);
    break;
  case SYS_yield:
    cxt->a0 = (reg_t)sys_yield();
    break;
  case SYS_console_edit:
    cxt->a0 = (reg_t)sys_console_edit((int)cxt->a0, (const char *)cxt->a1,
                                      (uint32_t)cxt->a2);
    break;
  case SYS_wait_u32:
    cxt->a0 = (reg_t)sys_wait_u32((volatile uint32_t *)cxt->a0,
                                  (uint32_t)cxt->a1);
    break;
  case SYS_wake_u32:
    cxt->a0 = (reg_t)sys_wake_u32((volatile uint32_t *)cxt->a0, (int)cxt->a1);
    break;
  default:
    kprintf("Unknown syscall no: %d\n", (int)syscall_num);
    cxt->a0 = (reg_t)-1;
    break;
  }
}
