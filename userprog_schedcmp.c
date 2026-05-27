#include "user_api.h"

void user_program_main(void) {
  if (schedcmp_run_service() != 0) {
    puts("schedcmp failed");
    proc_exit(-1);
  }
}
