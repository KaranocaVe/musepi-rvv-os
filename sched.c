#include "os.h"

// switch_to 由 entry.S 实现。
extern void switch_to(struct context *next);
extern void proc_exit(int status);

// ---------------------------------------------------------------------------
// 1. constants/types/globals
// ---------------------------------------------------------------------------

// HPC launcher 会经过 printf/vsnprintf 等较深调用链；1 KiB 用户栈已不足以
// 覆盖当前 benchmark 负载。这里统一提升到 4 KiB，给普通任务和后续扩展留余量。
#define TASK_STACK_SIZE 4096U
#define TASK_STACK_ALIGN 16U
#define TASK_PRIORITY_MIN 1U
#define TASK_PRIORITY_MAX 8U
#define SCHED_SMOKE_SWITCH_THRESHOLD 16U
#define VECTOR_AWARE_BIAS_LIMIT 4U
// 向量亲和性只在同优先级 ready queue 的头部窗口内生效，避免为追逐 live
// RVV context 深挖队列，反过来放大公平性和完工时间抖动。
#define VECTOR_AWARE_HEAD_WINDOW PLATFORM_ACTIVE_HARTS

enum task_state {
  TASK_UNUSED = 0,
  TASK_READY,
  TASK_RUNNING,
  TASK_BLOCKED,
  TASK_ZOMBIE,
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
#ifdef CONFIG_RVV
  void *rvv_allocation;
#endif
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
static uint8_t g_last_task_was_vector[MAXNUM_CPU];
static uint8_t g_vector_bias_streak[MAXNUM_CPU];
static volatile unsigned long g_sched_idle_kick_mask = 0UL;
static volatile uint32_t g_user_code_generation = 0U;
static uint32_t g_user_code_seen_generation[MAXNUM_CPU];
// 抽奖调度的伪随机状态受 g_sched_lock 保护。
static uint32_t g_lottery_state = 0x13572468U;
static int g_preemption_enabled = 0;

static uint64_t sched_cycle_now(void);
static void sched_validate_next_context_or_panic(reg_t hart, int previous,
                                                 int next,
                                                 struct context *next_context);
static void sched_sync_user_icache_if_needed(reg_t hart);
static int task_is_vector_locked(int task_id);
static int pick_next_task_vector_aware_locked(reg_t hart);
static int pick_highest_ready_priority_locked(void);
static int pick_matching_vector_task_locked(reg_t hart, uint32_t priority,
                                            int require_live_affinity,
                                            uint32_t scan_budget);
static void sched_update_bias_state_locked(reg_t hart, int next_task_id);
#ifdef CONFIG_RVV
static void sched_context_clear_rvv_area(struct context *context);
static void *sched_alloc_rvv_storage_raw(void);
static reg_t sched_align_rvv_area(reg_t address);
static void sched_context_attach_rvv_area(struct context *context, void *raw);
#endif
static int task_create_slot_with_flags_common(task_entry_t entry,
                                              reg_t entry_pc, int use_entry_pc,
                                              uint32_t priority, uint32_t flags,
                                              int start_ready,
                                              int *out_task_id);

// ---------------------------------------------------------------------------
// 2. context/idle helpers
// ---------------------------------------------------------------------------

#ifdef CONFIG_RVV
static void sched_context_clear_rvv_area(struct context *context) {
  uint8_t *bytes;

  if (context == NULL || context->rvv_area == 0U || g_rvv_context_bytes == 0U) {
    return;
  }

  bytes = (uint8_t *)context->rvv_area;
  for (size_t i = 0; i < (size_t)g_rvv_context_bytes; i++) {
    bytes[i] = 0;
  }
}

static void *sched_alloc_rvv_storage_raw(void) {
  size_t size;

  if (g_rvv_context_bytes == 0U || g_rvv_vlenb == 0U) {
    return NULL;
  }

  size = (size_t)g_rvv_context_bytes + (size_t)g_rvv_vlenb - 1U;
  return kmalloc(size);
}

static reg_t sched_align_rvv_area(reg_t address) {
  reg_t mask;

  if (g_rvv_vlenb == 0U) {
    return address;
  }

  mask = g_rvv_vlenb - 1U;
  return (address + mask) & ~mask;
}

static void sched_context_attach_rvv_area(struct context *context, void *raw) {
  if (context == NULL) {
    panic("attach rvv area null context");
  }
  if (raw == NULL) {
    panic("attach rvv area null storage");
  }

  context->rvv_area = sched_align_rvv_area((reg_t)raw);
  sched_context_clear_rvv_area(context);
}
#endif

// 清空上下文保存区，但保留外置 RVV 保存区指针。
static void context_clear(struct context *context) {
  uint8_t *bytes = (uint8_t *)context;
#ifdef CONFIG_RVV
  reg_t rvv_area = context->rvv_area;
#endif

  for (size_t i = 0; i < sizeof(*context); i++) {
    bytes[i] = 0;
  }

#ifdef CONFIG_RVV
  context->rvv_area = rvv_area;
  sched_context_clear_rvv_area(context);
#endif
}

// 将寄存器值向下对齐到 alignment 边界。
static inline reg_t align_down_reg(reg_t value, uint32_t alignment) {
  return value & ~((reg_t)alignment - 1U);
}

static inline reg_t sched_initial_status(reg_t base) {
  return base;
}

void sched_note_user_code_loaded(void) {
  asm volatile("fence.i" ::: "memory");
  (void)__sync_add_and_fetch(&g_user_code_generation, 1U);
}

static void sched_sync_user_icache_if_needed(reg_t hart) {
  uint32_t generation;

  if (hart >= MAXNUM_CPU) {
    panic("icache sync hart out of range");
  }

  generation = g_user_code_generation;
  if (g_user_code_seen_generation[hart] == generation) {
    return;
  }

  asm volatile("fence.i" ::: "memory");
  __sync_synchronize();
  g_user_code_seen_generation[hart] = generation;
}

#ifdef CONFIG_RVV
static reg_t sched_task_initial_vs(uint32_t flags) {
  return (flags & TASK_FLAG_VECTOR) != 0U ? SSTATUS_VS_CLEAN : SSTATUS_VS_OFF;
}

void sched_rvv_init(void) {
  reg_t vlenb;

  if (g_rvv_vlenb != 0U) {
    return;
  }

  vlenb = r_vlenb();
  if (vlenb == 0U) {
    panic("rvv vlenb is zero");
  }
  if ((vlenb & (vlenb - 1U)) != 0U) {
    panic("rvv vlenb is not power of two");
  }

  g_rvv_vlenb = vlenb;
  g_rvv_context_bytes =
      RVV_CONTEXT_META_BYTES + (reg_t)RVV_VECTOR_REGISTER_COUNT * vlenb;
}

void sched_rvv_init_hart(void) {
  reg_t vlenb;

  if (g_rvv_vlenb == 0U) {
    panic("rvv runtime not initialized");
  }

  vlenb = r_vlenb();
  if (vlenb != g_rvv_vlenb) {
    panic("rvv vlenb mismatch across harts");
  }
}

static void sched_task_reset_vs_locked(struct task *task) {
  task->context.status =
      sstatus_with_vs(task->context.status, sched_task_initial_vs(task->flags));
}

static int sched_context_holds_live_rvv_locked(const struct context *context) {
  if (context == NULL) {
    return 0;
  }

  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    if (g_rvv_live_context[hart] == context) {
      return 1;
    }
  }

  return 0;
}

static int sched_task_rvv_owned_by_other_hart_locked(int task_id, reg_t hart) {
  struct context *context;

  if (task_id < 0 || task_id >= g_task_count) {
    return 0;
  }

  context = &g_tasks[task_id].context;
  for (int other = 0; other < MAXNUM_CPU; other++) {
    if ((reg_t)other == hart) {
      continue;
    }
    if (g_rvv_live_context[other] == context) {
      return 1;
    }
  }

  return 0;
}

static int sched_task_matches_live_rvv_hart_locked(int task_id, reg_t hart) {
  if (hart >= MAXNUM_CPU || task_id < 0 || task_id >= g_task_count) {
    return 0;
  }

  return g_rvv_live_context[hart] == &g_tasks[task_id].context;
}
#endif

// hart 无可运行任务时进入的低功耗空闲循环。
static void idle_hart_loop(void) {
  while (1) {
    asm volatile("wfi");
  }
}

static void sched_queue_idle_kick_locked(void) {
  unsigned long hart_mask = 0UL;
  reg_t self = r_tp();

  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    if ((reg_t)hart == self) {
      continue;
    }
    if (g_current_task[hart] == -1) {
      hart_mask |= (1UL << hart);
    }
  }

  if (hart_mask != 0UL) {
    g_sched_idle_kick_mask |= hart_mask;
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
  sched_queue_idle_kick_locked();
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

static void task_stats_live_copy_locked(int task_id, struct task_stats *stats) {
  *stats = g_tasks[task_id].stats;
  if (g_tasks[task_id].state == TASK_RUNNING) {
    uint64_t cycle_now = sched_cycle_now();

    if (cycle_now >= g_tasks[task_id].last_start_cycle) {
      stats->run_cycles += cycle_now - g_tasks[task_id].last_start_cycle;
    }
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

static int task_is_vector_locked(int task_id) {
  return task_id >= 0 && task_id < g_task_count &&
         (g_tasks[task_id].flags & TASK_FLAG_VECTOR) != 0U;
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
  proc_exit(0);
  panic("task returned unexpectedly");
}

static int task_alloc_slot_locked(void) {
  for (int task_id = 0; task_id < MAX_TASKS; task_id++) {
    if (g_tasks[task_id].state == TASK_UNUSED) {
      if (task_id >= g_task_count) {
        g_task_count = task_id + 1;
      }
      return task_id;
    }
  }
  return -1;
}

static void task_init_context(struct task *task, reg_t stack_top) {
  task->context.sp = stack_top;
  task->context.gp = r_gp();
  task->context.tp = 0;
  task->context.pc = (reg_t)task_bootstrap;
  // SPP=0 表示首次 sret 进入 U-mode，SPIE=1 表示返回后打开中断。
  task->context.status = sched_initial_status(SSTATUS_SPIE);
#ifdef CONFIG_RVV
  sched_task_reset_vs_locked(task);
#endif
}

static void task_init_context_from_pc(struct task *task, reg_t entry_pc,
                                      reg_t stack_top) {
  task->context.sp = stack_top;
  task->context.gp = r_gp();
  task->context.tp = 0;
  task->context.pc = entry_pc;
  task->context.status = sched_initial_status(SSTATUS_SPIE);
#ifdef CONFIG_RVV
  sched_task_reset_vs_locked(task);
#endif
}

static void task_init_ready(int task_id, task_entry_t entry,
                            void *stack_allocation, reg_t stack_top,
#ifdef CONFIG_RVV
                            void *rvv_allocation,
#endif
                            uint32_t priority, uint32_t flags) {
  struct task *task = &g_tasks[task_id];

  task_clear(task);
  task->entry = entry;
  task->stack_allocation = stack_allocation;
#ifdef CONFIG_RVV
  task->rvv_allocation = rvv_allocation;
  if ((flags & TASK_FLAG_VECTOR) != 0U) {
    sched_context_attach_rvv_area(&task->context, rvv_allocation);
  }
#endif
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

static void task_init_ready_from_pc(int task_id, reg_t entry_pc,
                                    void *stack_allocation, reg_t stack_top,
#ifdef CONFIG_RVV
                                    void *rvv_allocation,
#endif
                                    uint32_t priority, uint32_t flags) {
  struct task *task = &g_tasks[task_id];

  task_clear(task);
  task->entry = NULL;
  task->stack_allocation = stack_allocation;
#ifdef CONFIG_RVV
  task->rvv_allocation = rvv_allocation;
  if ((flags & TASK_FLAG_VECTOR) != 0U) {
    sched_context_attach_rvv_area(&task->context, rvv_allocation);
  }
#endif
  task->stack_top = stack_top;
  task->priority = task_normalize_priority(priority);
  task->flags = flags;
  task->state = TASK_READY;
  task->next_ready = -1;
  task->prev_ready = -1;
  task_stats_reset(&task->stats);
  task_init_context_from_pc(task, entry_pc, stack_top);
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
    if (g_tasks[task_id].state == TASK_RUNNING) {
      g_tasks[task_id].state = TASK_READY;
      ready_queue_push_back(task_id);
    }
  }
}

static struct context *task_run_context_locked(reg_t hart, int task_id,
                                               uint64_t cycle_now) {
  sched_sync_user_icache_if_needed(hart);
  g_current_task[hart] = task_id;
  g_tasks[task_id].state = TASK_RUNNING;
  g_tasks[task_id].run_count++;
  g_tasks[task_id].last_start_cycle = cycle_now;
  g_tasks[task_id].stats.context_switches++;
  // tp 是用户态 gethid 快路径之外的 hart 标识，也供 task_bootstrap 使用。
  g_tasks[task_id].context.tp = hart;
  return &g_tasks[task_id].context;
}

#ifdef CONFIG_RVV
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
#endif

static void sched_note_switch_locked(void) {
  g_scheduler_stats.total_switches++;
}

static uint64_t sched_cycle_now(void) {
  uint64_t cycle;

  asm volatile("rdcycle %0" : "=r"(cycle));
  return cycle;
}

static void sched_validate_next_context_or_panic(reg_t hart, int previous,
                                                 int next,
                                                 struct context *next_context) {
  reg_t next_pc;
  reg_t next_status;

  if (next_context == NULL) {
    kprintf("schedule invalid next context: hart=%d previous=%d next=%d "
            "ptr=(null)\n",
            (int)hart, previous, next);
    panic("schedule next context null");
  }

  next_pc = next_context->pc;
  next_status = next_context->status;
  if (next_pc != 0U) {
    return;
  }

  kprintf("schedule invalid next context: hart=%d previous=%d next=%d ptr=%p "
          "status=0x%lx tp=0x%lx sp=0x%lx\n",
          (int)hart, previous, next, (void *)next_context,
          (unsigned long)next_status, (unsigned long)next_context->tp,
          (unsigned long)next_context->sp);
  panic("schedule next context pc is zero");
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
#ifdef CONFIG_RVV
        reg_t hart = r_tp();
        if (sched_task_rvv_owned_by_other_hart_locked(task_id, hart)) {
          task_id = next;
          continue;
        }
#endif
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

static int pick_first_schedulable_task_locked(reg_t hart) {
#ifndef CONFIG_RVV
  (void)hart;
#endif
  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    int task_id = g_ready_queues[priority].head;

    while (task_id >= 0) {
#ifdef CONFIG_RVV
      int next = g_tasks[task_id].next_ready;
      if (sched_task_rvv_owned_by_other_hart_locked(task_id, hart)) {
        task_id = next;
        continue;
      }
#endif
      ready_queue_remove(task_id);
      return task_id;
    }
  }

  return -1;
}

static int pick_lottery_task_locked(void) {
  int fallback_priority;
  uint32_t total_weight = sched_ready_weight(&fallback_priority);
  uint32_t winning_ticket;
  reg_t hart = r_tp();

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
      int task_id = g_ready_queues[priority].head;

      while (task_id >= 0) {
#ifdef CONFIG_RVV
        int next = g_tasks[task_id].next_ready;
        if (sched_task_rvv_owned_by_other_hart_locked(task_id, hart)) {
          task_id = next;
          continue;
        }
#endif
        ready_queue_remove(task_id);
        return task_id;
      }
    }

    winning_ticket -= queue_weight;
  }

  if (fallback_priority < 0) {
    return -1;
  }

  return pick_first_schedulable_task_locked(hart);
}

// 选择下一个任务：前台任务优先，否则按优先级权重抽奖。
static int pick_next_task_locked(void) {
  int foreground = pick_foreground_task_locked();

  if (foreground >= 0) {
    return foreground;
  }

  return pick_lottery_task_locked();
}

static int pick_highest_ready_priority_locked(void) {
  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    if (g_ready_queues[priority].task_count != 0U) {
      return priority;
    }
  }

  return -1;
}

static int pick_matching_vector_task_locked(reg_t hart, uint32_t priority,
                                            int require_live_affinity,
                                            uint32_t scan_budget) {
  int task_id;
  uint32_t scanned = 0U;

  if (priority < TASK_PRIORITY_MIN || priority > TASK_PRIORITY_MAX) {
    return -1;
  }
  if (scan_budget == 0U) {
    scan_budget = 1U;
  }

  task_id = g_ready_queues[priority].head;
  while (task_id >= 0 && scanned < scan_budget) {
    struct task *task = &g_tasks[task_id];
    int next = task->next_ready;

    scanned++;
    if ((task->flags & TASK_FLAG_VECTOR) == 0U) {
      task_id = next;
      continue;
    }
#ifdef CONFIG_RVV
    if (sched_task_rvv_owned_by_other_hart_locked(task_id, hart)) {
      task_id = next;
      continue;
    }
    if (require_live_affinity &&
        !sched_task_matches_live_rvv_hart_locked(task_id, hart)) {
      task_id = next;
      continue;
    }
#else
    (void)hart;
    (void)require_live_affinity;
#endif
    ready_queue_remove(task_id);
    return task_id;
  }

  return -1;
}

static int pick_next_task_vector_aware_locked(reg_t hart) {
  int foreground = pick_foreground_task_locked();
  int highest_priority;

  if (foreground >= 0) {
    return foreground;
  }

  highest_priority = pick_highest_ready_priority_locked();
  if (highest_priority < 0) {
    return -1;
  }

  if (hart < MAXNUM_CPU && g_last_task_was_vector[hart] != 0U &&
      g_vector_bias_streak[hart] < VECTOR_AWARE_BIAS_LIMIT) {
    int vector_task = pick_matching_vector_task_locked(
        hart, (uint32_t)highest_priority, 1, VECTOR_AWARE_HEAD_WINDOW);

    if (vector_task >= 0) {
      g_scheduler_stats.vector_affinity_hits++;
      return vector_task;
    }

    vector_task = pick_matching_vector_task_locked(
        hart, (uint32_t)highest_priority, 0, VECTOR_AWARE_HEAD_WINDOW);
    if (vector_task >= 0) {
      return vector_task;
    }
  }

  return pick_lottery_task_locked();
}

static void sched_update_bias_state_locked(reg_t hart, int next_task_id) {
  int next_is_vector = task_is_vector_locked(next_task_id);

  if (hart >= MAXNUM_CPU) {
    return;
  }

  if (next_task_id < 0) {
    g_last_task_was_vector[hart] = 0U;
    g_vector_bias_streak[hart] = 0U;
    return;
  }

  if (next_is_vector) {
    if (g_last_task_was_vector[hart] != 0U &&
        g_vector_bias_streak[hart] < 0xffU) {
      g_vector_bias_streak[hart]++;
    } else {
      g_vector_bias_streak[hart] = 1U;
    }
    g_last_task_was_vector[hart] = 1U;
    return;
  }

  g_last_task_was_vector[hart] = 0U;
  g_vector_bias_streak[hart] = 0U;
}

static int pick_next_task_for_policy_locked(reg_t hart) {
  switch (g_sched_policy) {
  case SCHED_POLICY_BASELINE:
    return pick_next_task_locked();
  case SCHED_POLICY_VECTOR_AWARE:
    return pick_next_task_vector_aware_locked(hart);
  default:
    return pick_next_task_locked();
  }
}

static void sched_reset_stats_locked(void) {
  uint64_t cycle_now = sched_cycle_now();

  scheduler_stats_reset(&g_scheduler_stats);
  g_smoke_stats_emitted = 0;
  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    g_last_task_was_vector[hart] = 0U;
    g_vector_bias_streak[hart] = 0U;
  }
  for (int task_id = 0; task_id < g_task_count; task_id++) {
    task_stats_reset(&g_tasks[task_id].stats);
    g_tasks[task_id].run_count = 0U;
    if (g_tasks[task_id].state == TASK_RUNNING) {
      g_tasks[task_id].last_start_cycle = cycle_now;
    } else {
      g_tasks[task_id].last_start_cycle = 0U;
    }
  }
}

static int sched_should_emit_smoke_locked(void) {
  if (TASK_USER_MODE[0] == 's' && TASK_USER_MODE[1] == 'h') {
    return 0;
  }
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

void sched_lock(void) {
  spin_lock(&g_sched_lock);
}

void sched_unlock(void) {
  spin_unlock(&g_sched_lock);
  {
    unsigned long hart_mask =
        __sync_lock_test_and_set(&g_sched_idle_kick_mask, 0UL);

    if (hart_mask != 0UL) {
      (void)sbi_send_ipi(hart_mask, 0UL);
    }
  }
}

// 初始化调度器全局状态，并初始化当前 hart 的本地调度状态。
void sched_init(void) {
#ifdef CONFIG_RVV
  if (g_rvv_vlenb == 0U) {
    panic("sched_init before rvv runtime init");
  }
#endif
  for (int i = 0; i < MAX_TASKS; i++) {
    task_clear(&g_tasks[i]);
    g_tasks[i].state = TASK_UNUSED;
  }
  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    context_clear(&g_idle_contexts[hart]);
    g_current_task[hart] = -1;
    g_last_task_was_vector[hart] = 0U;
    g_vector_bias_streak[hart] = 0U;
#ifdef CONFIG_RVV
    g_rvv_live_context[hart] = NULL;
    g_rvv_switch_save_context[hart] = NULL;
    g_rvv_switch_restore_needed[hart] = 0U;
#endif
  }
  for (uint32_t priority = TASK_PRIORITY_MIN; priority <= TASK_PRIORITY_MAX;
       priority++) {
    ready_queue_reset(&g_ready_queues[priority]);
  }

  spinlock_init(&g_sched_lock);
  g_task_count = 0;
  scheduler_stats_reset(&g_scheduler_stats);
  g_sched_policy = SCHED_POLICY_BASELINE;
  g_sched_idle_kick_mask = 0UL;
  g_lottery_state = 0x13572468U;
  g_preemption_enabled = 0;
  proc_init();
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
#ifdef CONFIG_RVV
  sched_rvv_init_hart();
#endif
  proc_init_hart();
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
int sched_can_preempt(void) {
  return g_preemption_enabled && g_task_count > 0;
}

int sched_set_policy(enum sched_policy policy) {
  int ok = 0;

  spin_lock(&g_sched_lock);
  if (policy == SCHED_POLICY_BASELINE || policy == SCHED_POLICY_VECTOR_AWARE) {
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
  task_stats_live_copy_locked(task_id, stats);
  spin_unlock(&g_sched_lock);
  return 0;
}

int sched_get_task_snapshot(int task_id, struct sched_task_snapshot *snapshot) {
  if (snapshot == NULL) {
    return -1;
  }

  spin_lock(&g_sched_lock);
  if (task_id < 0 || task_id >= g_task_count) {
    spin_unlock(&g_sched_lock);
    return -1;
  }
  snapshot->task_id = (uint32_t)task_id;
  snapshot->priority = g_tasks[task_id].priority;
  snapshot->flags = g_tasks[task_id].flags;
  snapshot->run_count = g_tasks[task_id].run_count;
  task_stats_live_copy_locked(task_id, &snapshot->stats);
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

  kprintf(
      "policy=%s total_switches=%d vector_switches=%d vector_mixed_switches=%d "
      "vector_affinity_hits=%d scheduler_cycles=%ld foreground_guard=%s\n",
      sched_policy_name(policy), (int)stats.total_switches,
      (int)stats.vector_switches, (int)stats.vector_mixed_switches,
      (int)stats.vector_affinity_hits, (long)stats.scheduler_cycles, "ok");
  kprintf("kernel=stats-probe variant=%s cycles=%ld context_switches=%d "
          "vector_saves=%d vector_restores=%d scheduler_cycles=%ld result=ok\n",
          sched_policy_name(policy), (long)total_run_cycles,
          (int)total_context_switches, (int)total_vector_saves,
          (int)total_vector_restores, (long)stats.scheduler_cycles);
  return 0;
}

// 创建任务并指定调度优先级和任务标志。
static int task_create_slot_with_flags_common(task_entry_t entry,
                                              reg_t entry_pc, int use_entry_pc,
                                              uint32_t priority, uint32_t flags,
                                              int start_ready,
                                              int *out_task_id) {
  void *stack_allocation;
#ifdef CONFIG_RVV
  void *rvv_allocation = NULL;
#endif
  reg_t stack_top;
  int task_id;

  if ((use_entry_pc == 0 && entry == NULL) ||
      (use_entry_pc != 0 && entry_pc == 0U) || priority == 0U ||
      out_task_id == NULL) {
    return -1;
  }

  stack_allocation = kmalloc(TASK_STACK_SIZE + TASK_STACK_ALIGN - 1U);
  if (stack_allocation == NULL) {
    return -1;
  }
  stack_top = task_stack_top(stack_allocation);

#ifdef CONFIG_RVV
  if ((flags & TASK_FLAG_VECTOR) != 0U) {
    rvv_allocation = sched_alloc_rvv_storage_raw();
    if (rvv_allocation == NULL) {
      kfree(stack_allocation);
      return -1;
    }
  }
#endif

  spin_lock(&g_sched_lock);
  task_id = task_alloc_slot_locked();
  if (task_id < 0) {
    spin_unlock(&g_sched_lock);
    kfree(stack_allocation);
#ifdef CONFIG_RVV
    if (rvv_allocation != NULL) {
      kfree(rvv_allocation);
    }
#endif
    return -1;
  }

  if (use_entry_pc != 0) {
    task_init_ready_from_pc(task_id, entry_pc, stack_allocation, stack_top,
#ifdef CONFIG_RVV
                            rvv_allocation,
#endif
                            priority, flags);
  } else {
    task_init_ready(task_id, entry, stack_allocation, stack_top,
#ifdef CONFIG_RVV
                    rvv_allocation,
#endif
                    priority, flags);
  }
  if (!start_ready && g_tasks[task_id].state == TASK_READY) {
    ready_queue_remove(task_id);
    g_tasks[task_id].state = TASK_BLOCKED;
  }
  spin_unlock(&g_sched_lock);

  *out_task_id = task_id;
  return 0;
}

int task_create_slot_with_flags_suspended(task_entry_t entry, uint32_t priority,
                                          uint32_t flags) {
  int task_id = -1;

  if (task_create_slot_with_flags_common(entry, 0U, 0, priority, flags, 0,
                                         &task_id) != 0) {
    return -1;
  }
  return task_id;
}

int task_create_slot_with_flags(task_entry_t entry, uint32_t priority,
                                uint32_t flags) {
  int task_id = -1;

  if (entry == NULL || priority == 0U) {
    return -1;
  }
  if (task_create_slot_with_flags_common(entry, 0U, 0, priority, flags, 1,
                                         &task_id) != 0) {
    return -1;
  }
  return task_id;
}

int task_create_with_flags(task_entry_t entry, uint32_t priority,
                           uint32_t flags) {
  return task_create_slot_with_flags(entry, priority, flags) >= 0 ? 0 : -1;
}

int task_create_slot_from_pc(reg_t entry_pc, uint32_t priority,
                             uint32_t flags) {
  int task_id = -1;

  if (entry_pc == 0U || priority == 0U) {
    return -1;
  }
  if (task_create_slot_with_flags_common(NULL, entry_pc, 1, priority, flags, 1,
                                         &task_id) != 0) {
    return -1;
  }
  return task_id;
}

int task_create_slot_from_pc_suspended(reg_t entry_pc, uint32_t priority,
                                       uint32_t flags) {
  int task_id = -1;

  if (task_create_slot_with_flags_common(NULL, entry_pc, 1, priority, flags, 0,
                                         &task_id) != 0) {
    return -1;
  }
  return task_id;
}

// 创建普通后台任务。
int task_create(task_entry_t entry, uint32_t priority) {
  return task_create_with_flags(entry, priority, 0U);
}

// 判断当前 hart 正在运行的任务是否为前台任务。
int task_current_is_foreground(void) {
  reg_t hart = r_tp();

  if (hart >= MAXNUM_CPU) {
    return 0;
  }
  if (proc_current_is_foreground()) {
    return 1;
  }

  spin_lock(&g_sched_lock);
  {
    int current = g_current_task[hart];
    int is_foreground = 0;

    if (current >= 0 && current < g_task_count) {
      is_foreground = (g_tasks[current].flags & TASK_FLAG_FOREGROUND) != 0U;
    }
    spin_unlock(&g_sched_lock);
    return is_foreground;
  }
}

#ifdef CONFIG_RVV
int sched_rvv_context_enabled(void) {
  return g_rvv_vlenb != 0U;
}

void sched_note_vector_save(struct context *context) {
  int task_id;
  reg_t hart = r_tp();

  spin_lock(&g_sched_lock);
  task_id = sched_task_id_from_context_locked(context);
  if (task_id >= 0) {
    g_tasks[task_id].stats.vector_saves++;
    g_tasks[task_id].context.status =
        sstatus_with_vs(g_tasks[task_id].context.status, SSTATUS_VS_CLEAN);
  }
  if (hart < MAXNUM_CPU) {
    if (g_rvv_live_context[hart] == context) {
      g_rvv_live_context[hart] = NULL;
    }
    if (g_rvv_switch_save_context[hart] == context) {
      g_rvv_switch_save_context[hart] = NULL;
    }
  }
  spin_unlock(&g_sched_lock);
}

void sched_note_vector_restore(struct context *context) {
  int task_id;
  reg_t hart = r_tp();

  spin_lock(&g_sched_lock);
  task_id = sched_task_id_from_context_locked(context);
  if (task_id >= 0) {
    g_tasks[task_id].stats.vector_restores++;
    g_tasks[task_id].context.status =
        sstatus_with_vs(g_tasks[task_id].context.status, SSTATUS_VS_CLEAN);
  }
  if (hart < MAXNUM_CPU) {
    g_rvv_live_context[hart] = context;
    g_rvv_switch_restore_needed[hart] = 0U;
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
  int prev_pid = -1;
  int next_pid = -1;

  if (hart >= MAXNUM_CPU) {
    panic("schedule bad hart");
  }

  cycle_start = sched_cycle_now();
  spin_lock(&g_sched_lock);
  previous = g_current_task[hart];
  if (previous >= 0) {
    prev_pid = proc_pid_for_task_locked(previous);
  }
  proc_prepare_schedule((int)hart, previous);
  task_make_ready_locked(previous);

  next = pick_next_task_for_policy_locked(hart);
  if (next >= 0) {
    next_pid = proc_pid_for_task_locked(next);
    next_context = task_run_context_locked(hart, next, cycle_start);
  } else {
    g_current_task[hart] = -1;
    next_context = sched_idle_context_for_hart(hart);
  }
  sched_update_bias_state_locked(hart, next);
#ifdef CONFIG_RVV
  g_rvv_switch_save_context[hart] = NULL;
  g_rvv_switch_restore_needed[hart] = 0U;
  if (next >= 0) {
    int will_save = 0;
    int will_restore = 0;
    reg_t next_vs = sstatus_vs(g_tasks[next].context.status);

    if ((g_tasks[next].flags & TASK_FLAG_VECTOR) != 0U &&
        g_rvv_live_context[hart] != NULL &&
        g_rvv_live_context[hart] != &g_tasks[next].context) {
      g_rvv_switch_save_context[hart] = g_rvv_live_context[hart];
      will_save = 1;
    }
    if ((g_tasks[next].flags & TASK_FLAG_VECTOR) != 0U &&
        !sched_context_holds_live_rvv_locked(&g_tasks[next].context) &&
        (next_vs == SSTATUS_VS_CLEAN || next_vs == SSTATUS_VS_DIRTY)) {
      g_rvv_switch_restore_needed[hart] = 1U;
      will_restore = 1;
    }
    if (will_save || will_restore) {
      g_scheduler_stats.vector_switches++;
      if (previous >= 0 && next >= 0 &&
          task_is_vector_locked(previous) != task_is_vector_locked(next)) {
        g_scheduler_stats.vector_mixed_switches++;
      }
    }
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

  sched_validate_next_context_or_panic(hart, previous, next, next_context);
  prof_note_schedule_event(previous, next, prev_pid, next_pid,
                           next_context->pc);
  switch_to(next_context);
  panic("switch_to returned unexpectedly");
}

// 通过 supervisor software interrupt 主动让出 CPU。
void task_yield(void) {
  w_sip(r_sip() | SIP_SSIP);
}

// 简单忙等延迟，仅用于实验任务输出节流。
void task_delay(volatile int count) {
  count *= 50000;
  while (count-- > 0) {
  }
}

int sched_current_task_index(void) {
  sched_lock();
  {
    int current = sched_current_task_index_locked();

    sched_unlock();
    return current;
  }
}

int sched_current_task_index_locked(void) {
  reg_t hart = r_tp();

  if (hart >= MAXNUM_CPU) {
    return -1;
  }
  return g_current_task[hart];
}

int sched_task_state(int task_index) {
  sched_lock();
  {
    int state = sched_task_state_locked(task_index);

    sched_unlock();
    return state;
  }
}

int sched_task_state_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return PROC_STATE_UNUSED;
  }

  switch (g_tasks[task_index].state) {
  case TASK_READY:
    return PROC_STATE_READY;
  case TASK_RUNNING:
    return PROC_STATE_RUNNING;
  case TASK_BLOCKED:
    return PROC_STATE_BLOCKED;
  case TASK_ZOMBIE:
    return PROC_STATE_ZOMBIE;
  default:
    return PROC_STATE_UNUSED;
  }
}

int sched_task_priority(int task_index) {
  sched_lock();
  {
    int priority = sched_task_priority_locked(task_index);

    sched_unlock();
    return priority;
  }
}

int sched_task_priority_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return -1;
  }
  return (int)g_tasks[task_index].priority;
}

uint32_t sched_task_flags(int task_index) {
  sched_lock();
  {
    uint32_t flags = sched_task_flags_locked(task_index);

    sched_unlock();
    return flags;
  }
}

uint32_t sched_task_flags_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return 0U;
  }
  return g_tasks[task_index].flags;
}

int sched_task_active_on_any_hart_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return 0;
  }

  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    if (g_current_task[hart] == task_index) {
      return 1;
    }
  }
  return 0;
}

int sched_set_task_state(int task_index, int state) {
  sched_lock();
  {
    int rc = sched_set_task_state_locked(task_index, state);

    sched_unlock();
    return rc;
  }
}

int sched_set_task_state_locked(int task_index, int state) {
  if (task_index < 0 || task_index >= g_task_count) {
    return -1;
  }

  if (g_tasks[task_index].in_ready_queue) {
    ready_queue_remove(task_index);
  }
  switch (state) {
  case PROC_STATE_READY:
    g_tasks[task_index].state = TASK_READY;
    ready_queue_push_back(task_index);
    break;
  case PROC_STATE_RUNNING:
    g_tasks[task_index].state = TASK_RUNNING;
    break;
  case PROC_STATE_BLOCKED:
    g_tasks[task_index].state = TASK_BLOCKED;
    break;
  case PROC_STATE_ZOMBIE:
    g_tasks[task_index].state = TASK_ZOMBIE;
    break;
  default:
    g_tasks[task_index].state = TASK_UNUSED;
    break;
  }
  return 0;
}

int sched_wake_task(int task_index) {
  sched_lock();
  {
    int rc = sched_wake_task_locked(task_index);

    sched_unlock();
    return rc;
  }
}

int sched_wake_task_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return -1;
  }

  if (g_tasks[task_index].state == TASK_BLOCKED) {
    g_tasks[task_index].state = TASK_READY;
    ready_queue_push_back(task_index);
  }
  return 0;
}

int sched_reap_task(int task_index) {
  sched_lock();
  {
    int rc = sched_reap_task_locked(task_index);

    sched_unlock();
    return rc;
  }
}

int sched_reap_task_locked(int task_index) {
  if (task_index < 0 || task_index >= g_task_count) {
    return -1;
  }

  if (g_tasks[task_index].in_ready_queue) {
    ready_queue_remove(task_index);
  }
  if (g_tasks[task_index].stack_allocation != NULL) {
    kfree(g_tasks[task_index].stack_allocation);
  }
#ifdef CONFIG_RVV
  if (g_tasks[task_index].rvv_allocation != NULL) {
    kfree(g_tasks[task_index].rvv_allocation);
  }
#endif
  task_clear(&g_tasks[task_index]);
  g_tasks[task_index].state = TASK_UNUSED;
  return 0;
}

int sched_resume_blocked_syscall_locked(int task_index, reg_t retval) {
  if (task_index < 0 || task_index >= g_task_count) {
    return -1;
  }
  if (g_tasks[task_index].state != TASK_BLOCKED) {
    return -1;
  }

  g_tasks[task_index].context.a0 = retval;
  g_tasks[task_index].context.pc += 4U;
  g_tasks[task_index].state = TASK_READY;
  ready_queue_push_back(task_index);
  return 0;
}
