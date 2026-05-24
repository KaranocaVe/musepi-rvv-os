#include "user_api.h"

void user_program_main(void) {
  char path[MEMFS_PATH_MAX];
  char buf[64];
  int fd;
  int n;

  if (proc_argc() < 1 || proc_getarg(0, path, sizeof(path)) != 0) {
    puts("cat: missing file");
    proc_exit(-1);
  }
  fd = open(path, O_RDONLY);
  if (fd < 0) {
    puts("cat failed");
    proc_exit(-1);
  }
  while ((n = read(fd, buf, sizeof(buf))) > 0) {
    (void)write(1, buf, (unsigned int)n);
  }
  (void)close(fd);
  (void)write(1, "\n", 1U);
  if (n < 0) {
    proc_exit(-1);
  }
}
