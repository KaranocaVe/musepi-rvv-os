#include "user_api.h"

void user_program_main(void) {
  if (hpc_run_service() != 0) {
    puts("hpc failed");
    proc_exit(-1);
  }
}
