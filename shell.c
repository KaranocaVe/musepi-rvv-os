#include "task_runtime.h"
#include "user_api.h"

static int shell_str_eq(const char *lhs, const char *rhs) {
  int i = 0;

  if (lhs == NULL || rhs == NULL) {
    return 0;
  }
  while (lhs[i] != '\0' && rhs[i] != '\0') {
    if (lhs[i] != rhs[i]) {
      return 0;
    }
    i++;
  }
  return lhs[i] == rhs[i];
}

static int shell_str_len(const char *s) {
  int len = 0;

  if (s == NULL) {
    return 0;
  }
  while (s[len] != '\0') {
    len++;
  }
  return len;
}

static int shell_parse_int(const char *s) {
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

static int parse_words(char *line, char *argv[], int max_args) {
  int argc = 0;
  int i = 0;

  while (line != NULL && line[i] != '\0' && argc < max_args) {
    while (line[i] == ' ' || line[i] == '\t') {
      i++;
    }
    if (line[i] == '\0') {
      break;
    }
    argv[argc++] = &line[i];
    while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t') {
      i++;
    }
    if (line[i] == '\0') {
      break;
    }
    line[i++] = '\0';
  }

  return argc;
}

static void print_prompt(void) { printf("musepi$ "); }

static void shell_cmd_help(void) {
  puts("help ps run wait kill exit ls cd pwd cat write touch rm mkdir clear stats policy bench hpc schedcmp");
}

static void shell_cmd_ps(void) {
  struct proc_info infos[MAX_TASKS];
  int count = ps(infos, MAX_TASKS);

  if (count < 0) {
    puts("ps failed");
    return;
  }
  puts("pid ppid state name");
  for (int i = 0; i < count; i++) {
    printf("%d %d %d %s\n", infos[i].pid, infos[i].ppid, infos[i].state,
           infos[i].name);
  }
}

static void shell_cmd_pwd(void) {
  char cwd[MEMFS_PATH_MAX];

  if (getcwd(cwd, sizeof(cwd)) != 0) {
    puts("pwd failed");
    return;
  }
  puts(cwd);
}

static void shell_cmd_ls(const char *path) {
  int fd;
  struct dirent ent;
  const char *target = path != NULL ? path : ".";

  fd = open(target, O_RDONLY);
  if (fd < 0) {
    puts("ls failed");
    return;
  }
  while (readdir(fd, &ent) > 0) {
    printf("%s%s\n", ent.name, ent.type == MEMFS_TYPE_DIR ? "/" : "");
  }
  (void)close(fd);
}

static void shell_cmd_cat(const char *path) {
  int fd;
  char buf[64];
  int n;

  if (path == NULL) {
    puts("cat: missing file");
    return;
  }
  fd = open(path, O_RDONLY);
  if (fd < 0) {
    puts("cat failed");
    return;
  }
  while ((n = read(fd, buf, sizeof(buf))) > 0) {
    (void)write(1, buf, (unsigned int)n);
  }
  (void)close(fd);
  if (n >= 0) {
    (void)write(1, "\n", 1U);
  }
}

