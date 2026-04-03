#include "os.h"

#define CMD_BUFFER_SIZE 64U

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

static void command_task(void) {
  char command[CMD_BUFFER_SIZE];
  uint32_t length = 0;

  command_put_prompt("Task cmd: Created! ");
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
      length = 0;
      continue;
    }

    if (length + 1U < CMD_BUFFER_SIZE) {
      command[length++] = (char)ch;
      uart_putc((char)ch);
    }
  }
}

void os_main(void) {
  create_task_or_panic(command_task, 1);
}
