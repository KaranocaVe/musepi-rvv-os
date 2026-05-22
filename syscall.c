#include "syscall.h"
#include "os.h"
#include "user_api.h"

#define SYS_WRITE_MAX 1024U
#define SYS_READ_MAX 1024U

// 将当前 hart id 写入用户提供的指针，成功返回 0。
static int sys_gethid(unsigned int *ptr_hid) {
  if (ptr_hid == NULL) {
    return -1;
  }

  *ptr_hid = (unsigned int)r_tp();
  return 0;
}

// 将用户缓冲区内容写到控制台，返回实际写出的字节数。
static int sys_write(const char *buf, uint32_t count) {
  uint32_t written = 0;

  if (buf == NULL) {
    return -1;
  }

  if (count > SYS_WRITE_MAX) {
    count = SYS_WRITE_MAX;
  }

  // 所有用户输出都经过同一把控制台锁，避免多 hart 字符级交织。
  console_acquire();
  for (written = 0; written < count; written++) {
    uart_putc_raw(buf[written]);
  }
  console_release();

  return (int)written;
}

// 从全局 UART 输入缓冲读取数据；只有前台任务可以读取。
static int sys_read(char *buf, uint32_t count) {
  if (buf == NULL) {
    return -1;
  }

  // 固定前台任务模型：只有前台任务可以消费全局键盘输入。
  if (!task_current_is_foreground()) {
    return -1;
  }

  if (count > SYS_READ_MAX) {
    count = SYS_READ_MAX;
  }

  return uart_read(buf, count);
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

static int sys_stats_dump(void) { return sched_dump_stats(); }

static int sys_sched_set_policy(int policy) {
  if (policy != (int)SCHED_POLICY_BASELINE &&
      policy != (int)SCHED_POLICY_VECTOR_AWARE) {
    return -1;
  }

  return sched_set_policy((enum sched_policy)policy);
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
  case SYS_write:
    cxt->a0 = (reg_t)sys_write((const char *)cxt->a0, cxt->a1);
    break;
  case SYS_read:
    cxt->a0 = (reg_t)sys_read((char *)cxt->a0, cxt->a1);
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
  case SYS_sched_get_task_stats:
    cxt->a0 = (reg_t)sys_sched_get_task_stats(
        (int)cxt->a0, (struct hpc_task_stats *)cxt->a1);
    break;
  default:
    kprintf("Unknown syscall no: %d\n", (int)syscall_num);
    cxt->a0 = (reg_t)-1;
    break;
  }
}
