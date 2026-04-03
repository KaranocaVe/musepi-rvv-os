#include "os.h"

#define DEMO_DELAY 1000

static void create_task_or_panic(task_entry_t entry, uint32_t priority) {
  if (task_create(entry, priority) != 0) {
    panic("task_create failed");
  }
}

static void user_task0(void) {
  uart_puts("Task 0: Created!\n");
  while (1) {
    uart_puts("Task 0: Running...\n");
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

static void user_task1(void) {
  uart_puts("Task 1: Created!\n");
  while (1) {
    uart_puts("Task 1: Running...\n");
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

static void user_task2(void) {
  int trap_test_done = 0;

  uart_puts("Task 2: Created!\n");
  while (1) {
    uart_puts("Task 2: Running...\n");
    if (!trap_test_done) {
      trap_test();
      trap_test_done = 1;
    }
    task_delay(DEMO_DELAY);
    task_yield();
  }
}

void os_main(void) {
  create_task_or_panic(user_task0, 1);
  create_task_or_panic(user_task1, 2);
  create_task_or_panic(user_task2, 4);
}
