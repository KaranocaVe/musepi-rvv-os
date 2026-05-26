#ifndef __riscv_xlen
#define __riscv_xlen 64
#endif

#include "os.h"

// switch_to 由 entry.S 实现。
extern void switch_to(struct context *next);

// ---------------------------------------------------------------------------
// 1. constants/types/globals
// ---------------------------------------------------------------------------

#define MAX_TASKS 10
#define TASK_STACK_SIZE 1024U
#define TASK_STACK_ALIGN 16U
#define TASK_PRIORITY_MIN 1U
#define TASK_PRIORITY_MAX 8U
#define SCHED_SMOKE_SWITCH_THRESHOLD 16U

enum task_state {
  TASK_UNUSED = 0,
  TASK_READY,
  TASK_RUNNING,
};

struct ready_queue {
  int head;
  int tail;
  uint32_t task_count;
};

// 任务同时挂在优先级队列和上下文数组中；队列节点使用 task_id 索引链接，
// 避免动态分配队列节点。
struct task {
  struct context context;
  task_entry_t entry;
  void *stack_allocation;
  reg_t stack_top;
  uint32_t priority;
  uint32_t flags;
  uint32_t run_count;
  struct task_stats stats;
  enum task_state state;
  int next_ready;
  int prev_ready;
  int in_ready_queue;
  uint64_t last_start_cycle;
};

static struct task g_tasks[MAX_TASKS];
static struct ready_queue g_ready_queues[TASK_PRIORITY_MAX + 1U];
static struct context g_idle_contexts[MAXNUM_CPU];
static uint8_t g_idle_stacks[MAXNUM_CPU][TASK_STACK_SIZE]
    __attribute__((aligned(TASK_STACK_ALIGN)));
static struct spinlock g_sched_lock;
static int g_task_count = 0;
static int g_current_task[MAXNUM_CPU];
static struct scheduler_stats g_scheduler_stats;
static enum sched_policy g_sched_policy = SCHED_POLICY_BASELINE;
static int g_smoke_stats_emitted = 0;
#ifdef CONFIG_RVV
static int g_rvv_context_switch_enabled = 1;
#endif
// 抽奖调度的伪随机状态受 g_sched_lock 保护。
static uint32_t g_lottery_state = 0x13572468U;
static int g_preemption_enabled = 0;

static uint64_t sched_cycle_now(void);

// ---------------------------------------------------------------------------
// 2. context/idle helpers
// ---------------------------------------------------------------------------

// 清空上下文保存区。
static void context_clear(struct context *context) {
  uint8_t *bytes = (uint8_t *)context;

  for (size_t i = 0; i < sizeof(*context); i++) {
    bytes[i] = 0;
  }
}

// 将寄存器值向下对齐到 alignment 边界。
static inline reg_t align_down_reg(reg_t value, uint32_t alignment) {
  return value & ~((reg_t)alignment - 1U);
}

static inline reg_t sched_initial_status(reg_t base) {
#ifdef CONFIG_RVV
  return base | SSTATUS_VS_INITIAL;
#else
  return base;
#endif
}

// hart 无可运行任务时进入的低功耗空闲循环。
static void idle_hart_loop(void) {
  while (1) {
    asm volatile("nop");
  }
}

// 返回指定 hart 的 idle 上下文，并重置其栈、tp、pc 和 status。
static struct context *sched_idle_context_for_hart(reg_t hart) {
  struct context *idle;

  if (hart >= MAXNUM_CPU) {
    panic("idle hart out of range");
  }

  idle = &g_idle_contexts[hart];
  context_clear(idle);
  idle->sp = align_down_reg((reg_t)&g_idle_stacks[hart][TASK_STACK_SIZE],
                            TASK_STACK_ALIGN);
  idle->gp = r_gp();
  idle->tp = hart;
  idle->pc = (reg_t)idle_hart_loop;
  idle->status = sched_initial_status(SSTATUS_SPP | SSTATUS_SPIE);
  return idle;
}

// ---------------------------------------------------------------------------
// 3. ready queue helpers
// ---------------------------------------------------------------------------

// 清空单个 ready queue。
static void ready_queue_reset(struct ready_queue *queue) {
  queue->head = -1;
  queue->tail = -1;
  queue->task_count = 0;
}

// 将 READY 任务加入其优先级队列尾部，保持同优先级 FIFO。
static void ready_queue_push_back(int task_id) {
  struct task *task;
  struct ready_queue *queue;

  if (task_id < 0 || task_id >= MAX_TASKS) {
    panic("enqueue invalid task");
  }

  task = &g_tasks[task_id];
  if (task->state != TASK_READY) {
    panic("enqueue non-ready task");
  }
  if (task->in_ready_queue) {
    panic("task already queued");
  }

  queue = &g_ready_queues[task->priority];
  task->prev_ready = queue->tail;
  task->next_ready = -1;

  if (queue->tail >= 0) {
    g_tasks[queue->tail].next_ready = task_id;
  } else {
    queue->head = task_id;
  }

  queue->tail = task_id;
  queue->task_count++;
  task->in_ready_queue = 1;
}

// 从指定优先级队列头部取出任务。
static int ready_queue_pop_front(uint32_t priority) {
  struct ready_queue *queue = &g_ready_queues[priority];
  struct task *task;
  int task_id = queue->head;

  if (task_id < 0) {
    return -1;
  }

  task = &g_tasks[task_id];
  queue->head = task->next_ready;
  if (queue->head >= 0) {
    g_tasks[queue->head].prev_ready = -1;
  } else {
    queue->tail = -1;
  }

  queue->task_count--;
  task->next_ready = -1;
  task->prev_ready = -1;
  task->in_ready_queue = 0;
  return task_id;
}

// 前台任务可能不在队头，因此需要支持从队列中间摘除。
static void ready_queue_remove(int task_id) {
  struct task *task;
  struct ready_queue *queue;

  if (task_id < 0 || task_id >= MAX_TASKS) {
    panic("remove invalid task");
  }

  task = &g_tasks[task_id];
  if (!task->in_ready_queue) {
    panic("remove unqueued task");
  }

  queue = &g_ready_queues[task->priority];
  if (task->prev_ready >= 0) {
    g_tasks[task->prev_ready].next_ready = task->next_ready;
  } else {
    queue->head = task->next_ready;
  }

  if (task->next_ready >= 0) {
    g_tasks[task->next_ready].prev_ready = task->prev_ready;
  } else {
    queue->tail = task->prev_ready;
  }

  queue->task_count--;
  task->next_ready = -1;
  task->prev_ready = -1;
  task->in_ready_queue = 0;
}

// ---------------------------------------------------------------------------
// 4. task table helpers
// ---------------------------------------------------------------------------

// 清空任务描述符。
static void task_clear(struct task *task) {
  uint8_t *bytes = (uint8_t *)task;

  for (size_t i = 0; i < sizeof(*task); i++) {
    bytes[i] = 0;
  }
}

static void task_stats_reset(struct task_stats *stats) {
  uint8_t *bytes = (uint8_t *)stats;

  for (size_t i = 0; i < sizeof(*stats); i++) {
    bytes[i] = 0;
  }
}

static void scheduler_stats_reset(struct scheduler_stats *stats) {
  uint8_t *bytes = (uint8_t *)stats;

  for (size_t i = 0; i < sizeof(*stats); i++) {
    bytes[i] = 0;
  }
}

// 将任务优先级限制在调度器支持的范围内。
static uint32_t task_normalize_priority(uint32_t priority) {
  if (priority < TASK_PRIORITY_MIN) {
    return TASK_PRIORITY_MIN;
  }

  if (priority > TASK_PRIORITY_MAX) {
    return TASK_PRIORITY_MAX;
  }

  return priority;
}

static reg_t task_stack_top(void *stack_allocation) {
  return align_down_reg((reg_t)stack_allocation + TASK_STACK_SIZE +
                            TASK_STACK_ALIGN - 1U,
                        TASK_STACK_ALIGN);
}

// 新任务第一次被调度到时从这里进入用户任务入口。
static void task_bootstrap(void) {
  reg_t hart = r_tp();
  int task_id;

  // tp 由调度器在切换前写入 hart id，U-mode 任务不能直接读 mhartid。
  if (hart >= MAXNUM_CPU) {
    panic("bootstrap hart out of range");
  }

  task_id = g_current_task[hart];

  if (task_id < 0 || task_id >= g_task_count) {
    panic("invalid current task in bootstrap");
  }

  g_tasks[task_id].entry();
  panic("task returned unexpectedly");
}

static int task_alloc_slot_locked(void) {
  int task_id;

  if (g_task_count >= MAX_TASKS) {
    return -1;
  }

  task_id = g_task_count;
  g_task_count++;
  return task_id;
}

static void task_init_context(struct task *task, reg_t stack_top) {
  task->context.sp = stack_top;
  task->context.gp = r_gp();
  task->context.tp = 0;
  task->context.pc = (reg_t)task_bootstrap;
  // SPP=0 表示首次 sret 进入 U-mode，SPIE=1 表示返回后打开中断。
  task->context.status = sched_initial_status(SSTATUS_SPIE);
}

static void task_init_ready(int task_id, task_entry_t entry,
                            void *stack_allocation, reg_t stack_top,
                            uint32_t priority, uint32_t flags) {
  struct task *task = &g_tasks[task_id];

  task_clear(task);
  task->entry = entry;
  task->stack_allocation = stack_allocation;
  task->stack_top = stack_top;
  task->priority = task_normalize_priority(priority);
  task->flags = flags;
  task->state = TASK_READY;
  task->next_ready = -1;
  task->prev_ready = -1;
  task_stats_reset(&task->stats);
  task_init_context(task, stack_top);
  ready_queue_push_back(task_id);
}

static void task_make_ready_locked(int task_id) {
  if (task_id >= 0 && task_id < g_task_count &&
      g_tasks[task_id].state == TASK_RUNNING) {
    uint64_t cycle_now = sched_cycle_now();

    if (cycle_now >= g_tasks[task_id].last_start_cycle) {
      g_tasks[task_id].stats.run_cycles +=
          cycle_now - g_tasks[task_id].last_start_cycle;
    }
    g_tasks[task_id].stats.preemptions++;
    g_tasks[task_id].state = TASK_READY;
    ready_queue_push_back(task_id);
  }
}

static struct context *task_run_context_locked(reg_t hart, int task_id,
                                               uint64_t cycle_now) {
  g_current_task[hart] = task_id;
  g_tasks[task_id].state = TASK_RUNNING;
  g_tasks[task_id].run_count++;
  g_tasks[task_id].last_start_cycle = cycle_now;
  g_tasks[task_id].stats.context_switches++;
  // tp 是用户态 gethid 快路径之外的 hart 标识，也供 task_bootstrap 使用。
  g_tasks[task_id].context.tp = hart;
  return &g_tasks[task_id].context;
}

static int sched_task_id_from_context_locked(const struct context *context) {
  if (context == NULL) {
    return -1;
  }

  for (int task_id = 0; task_id < g_task_count; task_id++) {
    if (&g_tasks[task_id].context == context) {
      return task_id;
    }
  }

  return -1;
}

static void sched_note_switch_locked(void) {
  g_scheduler_stats.total_switches++;
}

static uint64_t sched_cycle_now(void) {
  uint64_t cycle;

  asm volatile("rdcycle %0" : "=r"(cycle));
  return cycle;
}

// ---------------------------------------------------------------------------
// 5. scheduling policy
// ---------------------------------------------------------------------------

// 生成抽奖调度使用的伪随机数。
static uint32_t lottery_next(void) {
  uint32_t x = g_lottery_state;

  if (x == 0U) {
    x = 1U;
  }

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_lottery_state = x;
  return x;
}

// 查找并摘除可运行的前台任务；没有前台任务时返回 -1。
static int pick_foreground_task_locked(void) {
  // 前台任务拥有读取键盘输入的资格，但仍应遵守“优先级越高越先运行”
  // 的调度语义；同优先级内保持 FIFO。
  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    int task_id = g_ready_queues[priority].head;

    while (task_id >= 0) {
      struct task *task = &g_tasks[task_id];
      int next = task->next_ready;

      if ((task->flags & TASK_FLAG_FOREGROUND) != 0U) {
        ready_queue_remove(task_id);
        return task_id;
      }

      task_id = next;
    }
  }

  return -1;
}

static uint32_t sched_ready_weight(int *fallback_priority) {
  uint32_t total_weight = 0;

  *fallback_priority = -1;
  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    uint32_t queue_tasks = g_ready_queues[priority].task_count;

    if (queue_tasks == 0U) {
      continue;
    }

    total_weight += (uint32_t)priority * queue_tasks;
    if (*fallback_priority < 0) {
      *fallback_priority = priority;
    }
  }

  return total_weight;
}

static int pick_lottery_task_locked(void) {
  int fallback_priority;
  uint32_t total_weight = sched_ready_weight(&fallback_priority);
  uint32_t winning_ticket;

  if (total_weight == 0U) {
    return -1;
  }

  // 以 priority * queue_length 作为权重，高优先级任务被选中的概率更高。
  winning_ticket = lottery_next() % total_weight;

  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    uint32_t queue_tasks = g_ready_queues[priority].task_count;
    uint32_t queue_weight;

    if (queue_tasks == 0U) {
      continue;
    }

    queue_weight = (uint32_t)priority * queue_tasks;
    if (winning_ticket < queue_weight) {
      return ready_queue_pop_front((uint32_t)priority);
    }

    winning_ticket -= queue_weight;
  }

  if (fallback_priority < 0) {
    return -1;
  }

  return ready_queue_pop_front((uint32_t)fallback_priority);
}

// 选择下一个任务：前台任务优先，否则按优先级权重抽奖。
static int pick_next_task_locked(void) {
  int foreground = pick_foreground_task_locked();

  if (foreground >= 0) {
    return foreground;
  }

  return pick_lottery_task_locked();
}

static int pick_next_task_for_policy_locked(void) {
  switch (g_sched_policy) {
  case SCHED_POLICY_BASELINE:
  case SCHED_POLICY_VECTOR_AWARE:
    return pick_next_task_locked();
  default:
    return pick_next_task_locked();
  }
}

static void sched_reset_stats_locked(void) {
  scheduler_stats_reset(&g_scheduler_stats);
  g_smoke_stats_emitted = 0;
  for (int task_id = 0; task_id < g_task_count; task_id++) {
    task_stats_reset(&g_tasks[task_id].stats);
    g_tasks[task_id].last_start_cycle = 0;
  }
}

static int sched_should_emit_smoke_locked(void) {
  if (g_smoke_stats_emitted) {
    return 0;
  }

  if (g_scheduler_stats.total_switches < SCHED_SMOKE_SWITCH_THRESHOLD) {
    return 0;
  }

  g_smoke_stats_emitted = 1;
  return 1;
}

// ---------------------------------------------------------------------------
// 6. public scheduler API
// ---------------------------------------------------------------------------

// 初始化调度器全局状态，并初始化当前 hart 的本地调度状态。
void sched_init(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
  task_clear(&g_tasks[i]);
  }
  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    context_clear(&g_idle_contexts[hart]);
    g_current_task[hart] = -1;
  }
  for (uint32_t priority = TASK_PRIORITY_MIN; priority <= TASK_PRIORITY_MAX;
       priority++) {
    ready_queue_reset(&g_ready_queues[priority]);
  }

  spinlock_init(&g_sched_lock);
  g_task_count = 0;
  scheduler_stats_reset(&g_scheduler_stats);
  g_sched_policy = SCHED_POLICY_BASELINE;
  g_lottery_state = 0x13572468U;
  g_preemption_enabled = 0;
#ifdef CONFIG_RVV
  g_rvv_context_switch_enabled = 1;
#endif
  sched_init_hart();
}

// 初始化当前 hart 的 idle 上下文和软件中断使能位。
void sched_init_hart(void) {
  reg_t hart = r_tp();

  if (hart >= MAXNUM_CPU) {
    panic("sched_init_hart bad hart");
  }

  g_current_task[hart] = -1;
  sched_idle_context_for_hart(hart);
  // 允许软件中断，主动 yield 也统一走 trap 保存现场。
  w_sie(r_sie() | SIE_SSIE);
}

// 允许定时器和软件中断触发真正的调度切换。
void sched_start(void) {
  spin_lock(&g_sched_lock);
  sched_reset_stats_locked();
  g_preemption_enabled = 1;
  spin_unlock(&g_sched_lock);
}

// 返回当前是否可以在陷入处理里执行调度。
int sched_can_preempt(void) { return g_preemption_enabled && g_task_count > 0; }

int sched_set_policy(enum sched_policy policy) {
  int ok = 0;

  spin_lock(&g_sched_lock);
  if (policy == SCHED_POLICY_BASELINE ||
      policy == SCHED_POLICY_VECTOR_AWARE) {
    g_sched_policy = policy;
    ok = 1;
  }
  spin_unlock(&g_sched_lock);
  return ok ? 0 : -1;
}

enum sched_policy sched_get_policy(void) {
  enum sched_policy policy;

  spin_lock(&g_sched_lock);
  policy = g_sched_policy;
  spin_unlock(&g_sched_lock);
  return policy;
}

const char *sched_policy_name(enum sched_policy policy) {
  switch (policy) {
  case SCHED_POLICY_BASELINE:
    return "baseline";
  case SCHED_POLICY_VECTOR_AWARE:
    return "vector-aware";
  default:
    return "unknown";
  }
}

void sched_reset_stats(void) {
  spin_lock(&g_sched_lock);
  sched_reset_stats_locked();
  spin_unlock(&g_sched_lock);
}

void sched_get_scheduler_stats(struct scheduler_stats *stats) {
  if (stats == NULL) {
    return;
  }

  spin_lock(&g_sched_lock);
  *stats = g_scheduler_stats;
  spin_unlock(&g_sched_lock);
}

int sched_get_task_stats(int task_id, struct task_stats *stats) {
  if (stats == NULL) {
    return -1;
  }

  spin_lock(&g_sched_lock);
  if (task_id < 0 || task_id >= g_task_count) {
    spin_unlock(&g_sched_lock);
    return -1;
  }
  *stats = g_tasks[task_id].stats;
  spin_unlock(&g_sched_lock);
  return 0;
}

int sched_dump_stats(void) {
  struct scheduler_stats stats;
  uint64_t total_run_cycles = 0;
  uint32_t total_context_switches = 0;
  uint32_t total_vector_saves = 0;
  uint32_t total_vector_restores = 0;
  enum sched_policy policy;

  spin_lock(&g_sched_lock);
  stats = g_scheduler_stats;
  policy = g_sched_policy;
  for (int task_id = 0; task_id < g_task_count; task_id++) {
    total_run_cycles += g_tasks[task_id].stats.run_cycles;
    total_context_switches += g_tasks[task_id].stats.context_switches;
    total_vector_saves += g_tasks[task_id].stats.vector_saves;
    total_vector_restores += g_tasks[task_id].stats.vector_restores;
  }
  spin_unlock(&g_sched_lock);

  kprintf("policy=%s total_switches=%d vector_switches=%d scheduler_cycles=%ld foreground_guard=%s\n",
          sched_policy_name(policy), (int)stats.total_switches,
          (int)stats.vector_switches, (long)stats.scheduler_cycles, "ok");
  kprintf("kernel=stats-probe variant=%s cycles=%ld context_switches=%d vector_saves=%d vector_restores=%d scheduler_cycles=%ld result=ok\n",
          sched_policy_name(policy), (long)total_run_cycles,
          (int)total_context_switches, (int)total_vector_saves,
          (int)total_vector_restores, (long)stats.scheduler_cycles);
  return 0;
}

// 创建任务并指定调度优先级和任务标志。
int task_create_with_flags(task_entry_t entry, uint32_t priority,
                           uint32_t flags) {
  void *stack_allocation;
  reg_t stack_top;
  int task_id;

  if (entry == NULL || priority == 0U) {
    return -1;
  }

  stack_allocation = kmalloc(TASK_STACK_SIZE + TASK_STACK_ALIGN - 1U);
  if (stack_allocation == NULL) {
    return -1;
  }
  stack_top = task_stack_top(stack_allocation);

  spin_lock(&g_sched_lock);
  task_id = task_alloc_slot_locked();
  if (task_id < 0) {
    spin_unlock(&g_sched_lock);
    kfree(stack_allocation);
    return -1;
  }

  task_init_ready(task_id, entry, stack_allocation, stack_top, priority, flags);
  spin_unlock(&g_sched_lock);
  return 0;
}

// 创建普通后台任务。
int task_create(task_entry_t entry, uint32_t priority) {
  return task_create_with_flags(entry, priority, 0U);
}

// 判断当前 hart 正在运行的任务是否为前台任务。
int task_current_is_foreground(void) {
  reg_t hart = r_tp();
  int current;
  int is_foreground = 0;

  if (hart >= MAXNUM_CPU) {
    return 0;
  }

  spin_lock(&g_sched_lock);
  current = g_current_task[hart];
  if (current >= 0 && current < g_task_count) {
    is_foreground = (g_tasks[current].flags & TASK_FLAG_FOREGROUND) != 0U;
  }
  spin_unlock(&g_sched_lock);
  return is_foreground;
}

#ifdef CONFIG_RVV
int sched_rvv_context_enabled(void) { return g_rvv_context_switch_enabled; }

void sched_note_vector_save(struct context *context) {
  int task_id;

  spin_lock(&g_sched_lock);
  task_id = sched_task_id_from_context_locked(context);
  if (task_id >= 0) {
    g_tasks[task_id].stats.vector_saves++;
  }
  spin_unlock(&g_sched_lock);
}

void sched_note_vector_restore(struct context *context) {
  int task_id;

  spin_lock(&g_sched_lock);
  task_id = sched_task_id_from_context_locked(context);
  if (task_id >= 0) {
    g_tasks[task_id].stats.vector_restores++;
  }
  spin_unlock(&g_sched_lock);
}

int sched_rvv_context_corruption_mode(void) {
#ifdef CONFIG_RVV_CONTEXT_CORRUPT
  return 1;
#else
  return 0;
#endif
}
#endif

// 执行一次调度并切换到下一个任务或当前 hart 的 idle 上下文。
void schedule(void) {
  reg_t hart = r_tp();
  struct context *next_context;
  uint64_t cycle_start;
  uint64_t cycle_end;
  int emit_smoke_stats;
  int previous;
  int next;

  if (hart >= MAXNUM_CPU) {
    panic("schedule bad hart");
  }

  cycle_start = sched_cycle_now();
  spin_lock(&g_sched_lock);
  previous = g_current_task[hart];
  task_make_ready_locked(previous);

  next = pick_next_task_for_policy_locked();
  if (next >= 0) {
    next_context = task_run_context_locked(hart, next, cycle_start);
  } else {
    g_current_task[hart] = -1;
    next_context = sched_idle_context_for_hart(hart);
  }
#ifdef CONFIG_RVV
  if (previous >= 0 || next >= 0) {
    g_scheduler_stats.vector_switches++;
  }
#endif
  sched_note_switch_locked();
  cycle_end = sched_cycle_now();
  g_scheduler_stats.scheduler_cycles += cycle_end - cycle_start;
  emit_smoke_stats = sched_should_emit_smoke_locked();
  spin_unlock(&g_sched_lock);

  if (emit_smoke_stats) {
    (void)sched_dump_stats();
  }

  switch_to(next_context);
  panic("switch_to returned unexpectedly");
}

// 通过 supervisor software interrupt 主动让出 CPU。
void task_yield(void) { w_sip(r_sip() | SIP_SSIP); }

// 简单忙等延迟，仅用于实验任务输出节流。
void task_delay(volatile int count) {
  count *= 50000;
  while (count-- > 0) {
  }
}
