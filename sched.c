#include "os.h"

/* defined in entry.S */
extern void switch_to(struct context *next);

#define MAX_TASKS 10
#define TASK_STACK_SIZE 1024U
#define TASK_STACK_ALIGN 16U
#define TASK_PRIORITY_MIN 1U
#define TASK_PRIORITY_MAX 8U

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

struct task {
  struct context context;
  task_entry_t entry;
  void *stack_allocation;
  reg_t stack_top;
  uint32_t priority;
  uint32_t run_count;
  enum task_state state;
  int next_ready;
  int prev_ready;
  int in_ready_queue;
};

static struct task g_tasks[MAX_TASKS];
static struct ready_queue g_ready_queues[TASK_PRIORITY_MAX + 1U];
static struct context g_idle_contexts[MAXNUM_CPU];
static uint8_t g_idle_stacks[MAXNUM_CPU][TASK_STACK_SIZE]
    __attribute__((aligned(TASK_STACK_ALIGN)));
static struct spinlock g_sched_lock;
static int g_task_count = 0;
static int g_current_task[MAXNUM_CPU];
static uint32_t g_lottery_state = 0x13572468U;
static int g_preemption_enabled = 0;

static void task_clear(struct task *task) {
  uint8_t *bytes = (uint8_t *)task;

  for (size_t i = 0; i < sizeof(*task); i++) {
    bytes[i] = 0;
  }
}

static void context_clear(struct context *context) {
  uint8_t *bytes = (uint8_t *)context;

  for (size_t i = 0; i < sizeof(*context); i++) {
    bytes[i] = 0;
  }
}

static inline reg_t align_down_reg(reg_t value, uint32_t alignment) {
  return value & ~((reg_t)alignment - 1U);
}

static void idle_hart_loop(void) {
  while (1) {
    asm volatile("wfi");
  }
}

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
  return idle;
}

static void ready_queue_reset(struct ready_queue *queue) {
  queue->head = -1;
  queue->tail = -1;
  queue->task_count = 0;
}

static uint32_t task_normalize_priority(uint32_t priority) {
  if (priority < TASK_PRIORITY_MIN) {
    return TASK_PRIORITY_MIN;
  }

  if (priority > TASK_PRIORITY_MAX) {
    return TASK_PRIORITY_MAX;
  }

  return priority;
}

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

static int pick_next_task_locked(void) {
  uint32_t total_weight = 0;
  uint32_t winning_ticket;
  int fallback_priority = -1;

  for (int priority = (int)TASK_PRIORITY_MAX;
       priority >= (int)TASK_PRIORITY_MIN; priority--) {
    uint32_t queue_tasks = g_ready_queues[priority].task_count;

    if (queue_tasks == 0U) {
      continue;
    }

    total_weight += (uint32_t)priority * queue_tasks;
    if (fallback_priority < 0) {
      fallback_priority = priority;
    }
  }

  if (total_weight == 0U) {
    return -1;
  }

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

static void task_bootstrap(void) {
  reg_t hart = r_mhartid();
  int task_id;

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
  g_lottery_state = 0x13572468U;
  g_preemption_enabled = 0;
  sched_init_hart();
}

void sched_init_hart(void) {
  reg_t hart = r_mhartid();

  if (hart >= MAXNUM_CPU) {
    panic("sched_init_hart bad hart");
  }

  g_current_task[hart] = -1;
  sched_idle_context_for_hart(hart);
  /* 允许 software interrupt，主动 yield 也统一走 trap 保存现场。 */
  w_mie(r_mie() | MIE_MSIE);
}

void sched_start(void) { g_preemption_enabled = 1; }

int sched_can_preempt(void) {
  return g_preemption_enabled && g_task_count > 0;
}

int task_create(task_entry_t entry, uint32_t priority) {
  struct task *task;
  void *stack_allocation;
  reg_t stack_top;
  uint32_t normalized_priority;
  int task_id;

  if (entry == NULL || priority == 0U) {
    return -1;
  }

  stack_allocation = kmalloc(TASK_STACK_SIZE + TASK_STACK_ALIGN - 1U);
  if (stack_allocation == NULL) {
    return -1;
  }

  stack_top = align_down_reg((reg_t)stack_allocation + TASK_STACK_SIZE +
                                 TASK_STACK_ALIGN - 1U,
                             TASK_STACK_ALIGN);

  spin_lock(&g_sched_lock);
  if (g_task_count >= MAX_TASKS) {
    spin_unlock(&g_sched_lock);
    kfree(stack_allocation);
    return -1;
  }

  task_id = g_task_count;
  g_task_count++;
  normalized_priority = task_normalize_priority(priority);
  task = &g_tasks[task_id];
  task_clear(task);
  task->entry = entry;
  task->stack_allocation = stack_allocation;
  task->stack_top = stack_top;
  task->priority = normalized_priority;
  task->state = TASK_READY;
  task->next_ready = -1;
  task->prev_ready = -1;
  task->context.sp = stack_top;
  task->context.gp = r_gp();
  task->context.tp = 0;
  task->context.pc = (reg_t)task_bootstrap;
  ready_queue_push_back(task_id);
  spin_unlock(&g_sched_lock);
  return 0;
}

void schedule(void) {
  reg_t hart = r_mhartid();
  struct context *next_context;
  int previous;
  int next;

  if (hart >= MAXNUM_CPU) {
    panic("schedule bad hart");
  }

  spin_lock(&g_sched_lock);
  previous = g_current_task[hart];

  if (previous >= 0 && previous < g_task_count &&
      g_tasks[previous].state == TASK_RUNNING) {
    g_tasks[previous].state = TASK_READY;
    ready_queue_push_back(previous);
  }

  next = pick_next_task_locked();
  if (next >= 0) {
    g_current_task[hart] = next;
    g_tasks[next].state = TASK_RUNNING;
    g_tasks[next].run_count++;
    g_tasks[next].context.tp = hart;
    next_context = &g_tasks[next].context;
  } else {
    g_current_task[hart] = -1;
    next_context = sched_idle_context_for_hart(hart);
  }
  spin_unlock(&g_sched_lock);

  switch_to(next_context);
  panic("switch_to returned unexpectedly");
}

void task_yield(void) { *(volatile uint32_t *)CLINT_MSIP(r_mhartid()) = 1; }

void task_delay(volatile int count) {
  count *= 50000;
  while (count-- > 0) {
  }
}
