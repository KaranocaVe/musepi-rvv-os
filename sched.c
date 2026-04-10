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
static int g_task_count = 0;
static int g_current_task = -1;
static uint32_t g_lottery_state = 0x13572468U;
static int g_preemption_enabled = 0;

static void task_clear(struct task *task) {
  uint8_t *bytes = (uint8_t *)task;

  for (size_t i = 0; i < sizeof(*task); i++) {
    bytes[i] = 0;
  }
}

static inline reg_t align_down_reg(reg_t value, uint32_t alignment) {
  return value & ~((reg_t)alignment - 1U);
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

static int task_is_selectable(int task_id, int excluded_task) {
  if (task_id < 0 || task_id >= g_task_count) {
    return 0;
  }

  if (task_id == excluded_task) {
    return 0;
  }

  return g_tasks[task_id].state != TASK_UNUSED;
}

static int pick_next_task(int excluded_task) {
  uint32_t total_tickets = 0;
  uint32_t winning_ticket;
  int fallback = -1;

  for (int i = 0; i < g_task_count; i++) {
    if (!task_is_selectable(i, excluded_task)) {
      continue;
    }

    total_tickets += g_tasks[i].priority;
    fallback = i;
  }

  if (total_tickets == 0U) {
    return -1;
  }

  winning_ticket = lottery_next() % total_tickets;

  for (int i = 0; i < g_task_count; i++) {
    if (!task_is_selectable(i, excluded_task)) {
      continue;
    }

    if (winning_ticket < g_tasks[i].priority) {
      return i;
    }

    winning_ticket -= g_tasks[i].priority;
  }

  return fallback;
}

static void task_bootstrap(void) {
  int task_id = g_current_task;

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

  g_task_count = 0;
  g_current_task = -1;
  g_lottery_state = 0x13572468U;
}

int task_create(task_entry_t entry, uint32_t priority) {
  struct task *task;
  void *stack_allocation;
  reg_t stack_top;

  if (entry == NULL || priority == 0U) {
    return -1;
  }

  if (g_task_count >= MAX_TASKS) {
    return -1;
  }

  stack_allocation = kmalloc(TASK_STACK_SIZE + TASK_STACK_ALIGN - 1U);
  if (stack_allocation == NULL) {
    return -1;
  }

  stack_top = align_down_reg((reg_t)stack_allocation + TASK_STACK_SIZE +
                                 TASK_STACK_ALIGN - 1U,
                             TASK_STACK_ALIGN);

  task = &g_tasks[g_task_count];
  task_clear(task);
  task->entry = entry;
  task->stack_allocation = stack_allocation;
  task->stack_top = stack_top;
  task->priority = priority;
  task->state = TASK_READY;
  task->context.sp = stack_top;
  task->context.gp = r_gp();
  task->context.tp = r_tp();
  task->context.ra = (reg_t)task_bootstrap;

  g_task_count++;
  return 0;
}

void schedule(void) {
  int previous = g_current_task;
  int next;

  if (g_task_count <= 0) {
    panic("scheduler has no task");
  }

  if (previous >= 0 && previous < g_task_count &&
      g_tasks[previous].state == TASK_RUNNING) {
    g_tasks[previous].state = TASK_READY;
  }

  /*
   * cooperative yield 只表示“重新参与调度”，
   * 并不强制下一次一定切到其他任务。
   * 这样每个任务被选中的概率才能严格按 priority 成比例。
   */
  next = pick_next_task(-1);
  if (next < 0) {
    panic("scheduler found no runnable task");
  }

  g_current_task = next;
  g_tasks[next].state = TASK_RUNNING;
  g_tasks[next].run_count++;

  switch_to(&g_tasks[next].context);
}

void task_yield(void) { schedule(); }

void task_delay(volatile int count) {
  count *= 5000;
  while (count-- > 0) {
  }
}
