#include "user_api.h"

static void userprog_zero(void *ptr, unsigned int size) {
  unsigned char *bytes = (unsigned char *)ptr;

  if (ptr == NULL) {
    return;
  }
  for (unsigned int i = 0; i < size; i++) {
    bytes[i] = 0;
  }
}

void _start(void) {
  extern void user_program_main(void);
  extern char __bss_start[];
  extern char __bss_end[];
  ptr_t bss_begin = (ptr_t)__bss_start;
  ptr_t bss_end = (ptr_t)__bss_end;

  if (bss_end > bss_begin) {
    userprog_zero((void *)bss_begin, (unsigned int)(bss_end - bss_begin));
  }
  user_program_main();
  proc_exit(0);
}

void user_program_runtime_yield(void) {
  (void)yield();
}

void user_program_busy_delay(int rounds) {
  if (rounds <= 0) {
    rounds = 1;
  }

  while (rounds-- > 0) {
    for (volatile int i = 0; i < 5000; i++) {
    }
    (void)yield();
  }
}
