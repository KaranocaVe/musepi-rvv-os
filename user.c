#include "os.h"

#define CMD_BUFFER_SIZE 64U
#define ACTIVE_TIMER_HARTS 3U
#define ALL_HARTS_BOOTSTRAPPED_MASK ((1U << ACTIVE_TIMER_HARTS) - 1U)

struct alarm_spec {
  const char *message;
  uint32_t timeout_ticks;
  uint32_t period_ticks;
  struct timer *handle;
};

static struct spinlock g_bootstrap_lock;
static volatile uint32_t g_bootstrap_mask = 0U;
static volatile uint32_t g_bootstrap_turn = 0U;

static struct alarm_spec g_alarm_hart0 = {
    "~~~~~~~~~software timer 3 ~~~~~~~~~~\n", 3U, 3U, NULL};
static struct alarm_spec g_alarm_hart1 = {
    "~~~~~~~~~software timer 5 ~~~~~~~~~~\n", 5U, 0U, NULL};
static struct alarm_spec g_alarm_hart2 = {
    "~~~~~~~~~software timer 7 ~~~~~~~~~~\n", 7U, 0U, NULL};

static void create_task_or_panic(task_entry_t entry, uint32_t priority) {
  if (task_create(entry, priority) != 0) {
    panic("task_create failed");
  }
}

static void command_put_prompt(const char *prompt) { uart_puts(prompt); }

static void command_echo_backspace(void) {
  uart_putc('\b');
  uart_putc(' ');
  uart_putc('\b');
}

static void alarm_callback(void *arg) {
  const struct alarm_spec *alarm = (const struct alarm_spec *)arg;

  if (alarm == NULL || alarm->message == NULL) {
    return;
  }

  uart_puts(alarm->message);
}

static struct timer *create_alarm_or_panic(struct alarm_spec *alarm) {
  struct timer *timer;

  if (alarm == NULL) {
    panic("alarm spec is null");
  }

  if (alarm->period_ticks != 0U) {
    timer = timer_create_periodic(alarm_callback, (void *)alarm,
                                  alarm->period_ticks);
  } else {
    timer = timer_create(alarm_callback, (void *)alarm, alarm->timeout_ticks);
  }

  if (timer == NULL) {
    panic("timer_create failed");
  }

  return timer;
}

static struct alarm_spec *alarm_for_hart(reg_t hart) {
  switch (hart) {
  case 0:
    return &g_alarm_hart0;
  case 1:
    return &g_alarm_hart1;
  case 2:
    return &g_alarm_hart2;
  default:
    return NULL;
  }
}

static void wait_for_bootstrap_turn(reg_t hart) {
  while (g_bootstrap_turn != (uint32_t)hart) {
  }
}

static void mark_hart_bootstrapped(reg_t hart) {
  spin_lock(&g_bootstrap_lock);
  g_bootstrap_mask |= (uint32_t)(1U << hart);
  g_bootstrap_turn = (uint32_t)hart + 1U;
  spin_unlock(&g_bootstrap_lock);
}

static void command_task(void) {
  char command[CMD_BUFFER_SIZE];
  uint32_t length = 0;

  command_put_prompt("Task cmd: Created!\nWhat should I do? ");
  while (1) {
    int ch = uart_getc();

    if (ch < 0) {
      task_yield();
      continue;
    }

    if (ch == '\b' || ch == 0x7f) {
      if (length > 0U) {
        length--;
        command_echo_backspace();
      }
      continue;
    }

    if (ch == '\n') {
      uart_puts("\r\n");

      if (length == 0U) {
        command_put_prompt("What should I do? ");
        continue;
      }

      command[length] = '\0';
      printf("The command is: %s\n", command);
      command_put_prompt("What should I do? ");
      length = 0U;
      continue;
    }

    if (length + 1U < CMD_BUFFER_SIZE) {
      command[length++] = (char)ch;
      uart_putc((char)ch);
    }
  }
}

void user_hart_bootstrap_init(void) {
  spinlock_init(&g_bootstrap_lock);
  g_bootstrap_mask = 0U;
  g_bootstrap_turn = 0U;
  g_alarm_hart0.handle = NULL;
  g_alarm_hart1.handle = NULL;
  g_alarm_hart2.handle = NULL;
}

void user_hart_bootstrap(reg_t hart) {
  struct alarm_spec *alarm = alarm_for_hart(hart);

  wait_for_bootstrap_turn(hart);
  printf("Hart %ld: Hello, World!\n", (long)hart);

  if (alarm != NULL) {
    alarm->handle = create_alarm_or_panic(alarm);
  }

  mark_hart_bootstrapped(hart);
}

int user_all_harts_bootstrapped(void) {
  return g_bootstrap_mask == ALL_HARTS_BOOTSTRAPPED_MASK;
}

void os_main(void) { create_task_or_panic(command_task, 1U); }
