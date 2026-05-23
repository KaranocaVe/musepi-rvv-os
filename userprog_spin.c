#include "user_api.h"

static int parse_int_local(const char *s) {
  int sign = 1;
  int value = 0;
  int i = 0;

  if (s == NULL) {
    return 0;
  }
  if (s[0] == '-') {
    sign = -1;
    i++;
  } else if (s[0] == '+') {
    i++;
  }
  while (s[i] >= '0' && s[i] <= '9') {
    value = value * 10 + (int)(s[i] - '0');
    i++;
  }
  return value * sign;
}

void user_program_main(void) {
  char arg[32];
  int loops = 100000;

  if (proc_argc() > 0 && proc_getarg(0, arg, sizeof(arg)) == 0) {
    loops = parse_int_local(arg);
    if (loops <= 0) {
      loops = 100000;
    }
  }

  while (loops-- > 0) {
    user_program_runtime_yield();
  }
}
