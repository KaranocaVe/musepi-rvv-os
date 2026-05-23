#include "user_api.h"

static int str_len_local(const char *s) {
  int len = 0;

  while (s != NULL && s[len] != '\0') {
    len++;
  }
  return len;
}

void user_program_main(void) {
  char path[MEMFS_PATH_MAX];
  char arg[PROC_ARG_BYTES];
  int fd;

  if (proc_argc() < 2 || proc_getarg(0, path, sizeof(path)) != 0) {
    puts("writefile: missing args");
    proc_exit(-1);
  }
  fd = open(path, O_CREATE | O_TRUNC | O_WRONLY);
  if (fd < 0) {
    puts("writefile failed");
    proc_exit(-1);
  }
  for (int i = 1; i < proc_argc(); i++) {
    if (proc_getarg(i, arg, sizeof(arg)) != 0) {
      continue;
    }
    if (i != 1) {
      (void)write(fd, " ", 1U);
    }
    (void)write(fd, arg, (unsigned int)str_len_local(arg));
  }
  (void)close(fd);
}
