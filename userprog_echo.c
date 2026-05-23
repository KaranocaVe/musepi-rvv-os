#include "user_api.h"

static int str_len_local(const char *s) {
  int len = 0;

  while (s != NULL && s[len] != '\0') {
    len++;
  }
  return len;
}

void user_program_main(void) {
  int argc = proc_argc();
  char arg[PROC_ARG_BYTES];

  for (int i = 0; i < argc; i++) {
    if (proc_getarg(i, arg, sizeof(arg)) != 0) {
      continue;
    }
    if (i != 0) {
      (void)write(1, " ", 1U);
    }
    (void)write(1, arg, (unsigned int)str_len_local(arg));
  }
  (void)write(1, "\n", 1U);
}
