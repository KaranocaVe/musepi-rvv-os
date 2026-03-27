#include "os.h"

#define DEMO_DELAY 200

static void create_task_or_panic(task_entry_t entry, uint32_t priority) {
  if (task_create(entry, priority) != 0) {
    panic("task_create failed");
  }
}

static void task_low(void) {
  int run_count = 0;

  uart_puts("[P1] task_low created\n");
  while (1) {
    run_count++;
    printf("[P1] run=%d\n", run_count);
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

static void task_mid(void) {
  int run_count = 0;

  uart_puts("[P2] task_mid created\n");
  while (1) {
    run_count++;
    printf("[P2] run=%d\n", run_count);
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

static void task_high(void) {
  int run_count = 0;

  uart_puts("[P4] task_high created\n");
  while (1) {
    run_count++;
    printf("[P4] run=%d\n", run_count);
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

void os_main(void) {
  create_task_or_panic(task_low, 1);
  create_task_or_panic(task_mid, 2);
  create_task_or_panic(task_high, 4);

  uart_puts("lottery scheduler ready: priorities = 1 / 2 / 4\n");
}
