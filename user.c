#include "os.h"

#define TASK_LOW_PRIORITY 1U
#define TASK_MID_PRIORITY 2U
#define TASK_HIGH_PRIORITY 4U

#define TASK_LOW_DELAY 300
#define TASK_MID_DELAY 240
#define TASK_HIGH_DELAY 180
#define TASK_REPORT_INTERVAL 4U

static void create_task_or_panic(task_entry_t entry, uint32_t priority) {
  if (task_create(entry, priority) != 0) {
    panic("task_create failed");
  }
}

static void preempt_demo_task(const char *name, uint32_t priority,
                              volatile int delay_count) {
  uint32_t local_counter = 0;

  printf("Task %s: Created! priority=%d\n", name, (int)priority);
  if (priority == TASK_LOW_PRIORITY) {
    uart_puts("Task P1: Yield once via software interrupt\n");
    task_yield();
  }

  while (1) {
    local_counter++;
    if (local_counter == 1U ||
        (local_counter % TASK_REPORT_INTERVAL) == 0U) {
      printf("Task %s: Running... local=%d\n", name, (int)local_counter);
    }
    task_delay(delay_count);
  }
}

static void low_priority_task(void) {
  preempt_demo_task("P1", TASK_LOW_PRIORITY, TASK_LOW_DELAY);
}

static void mid_priority_task(void) {
  preempt_demo_task("P2", TASK_MID_PRIORITY, TASK_MID_DELAY);
}

static void high_priority_task(void) {
  preempt_demo_task("P4", TASK_HIGH_PRIORITY, TASK_HIGH_DELAY);
}

void os_main(void) {
  create_task_or_panic(low_priority_task, TASK_LOW_PRIORITY);
  create_task_or_panic(mid_priority_task, TASK_MID_PRIORITY);
  create_task_or_panic(high_priority_task, TASK_HIGH_PRIORITY);

  printf("preemptive scheduler ready: priorities = %d / %d / %d\n",
         (int)TASK_LOW_PRIORITY, (int)TASK_MID_PRIORITY,
         (int)TASK_HIGH_PRIORITY);
}
