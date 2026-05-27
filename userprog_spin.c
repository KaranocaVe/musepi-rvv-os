#include "user_api.h"

void user_program_main(void) {
  char arg[32];
  int loops = 100000;

  if (proc_argc() > 0 && proc_getarg(0, arg, sizeof(arg)) == 0) {
    loops = util_parse_int(arg);
    if (loops <= 0) {
      loops = 100000;
    }
  }

  while (loops-- > 0) {
    user_program_runtime_yield();
  }
}
