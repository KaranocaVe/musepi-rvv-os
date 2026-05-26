#include "task_runtime.h"
#include "user_api.h"

static int shell_arg_is(char **argv, int argc, int index, const char *expected) {
  return index < argc && util_str_eq(argv[index], expected);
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

static const char *shell_state_name(int state) {
  switch (state) {
  case 0:
    return "unused";
  case 1:
    return "ready";
  case 2:
    return "run";
  case 3:
    return "block";
  case 4:
    return "zombie";
  default:
    return "?";
  }
}

static void shell_print_usage(const char *topic) {
  if (topic == NULL) {
    puts("commands:");
    puts("  help [cmd]          show commands or one command usage");
    puts("  ps                  list processes");
    puts("  run <prog> [args]   spawn a program");
    puts("  wait [pid]          wait any child or one child");
    puts("  kill <pid>          request process exit");
    puts("  ls [path]           list directory");
    puts("  cd <path>           change directory");
    puts("  pwd                 print current directory");
    puts("  cat <file>          print file contents");
    puts("  write <file> <txt>  overwrite file with text");
    puts("  touch <file>        create file if missing");
    puts("  rm <file>           remove file");
    puts("  mkdir <dir>         create directory");
    puts("  clear               clear screen");
    puts("  stats [show|reset]  scheduler counters");
    puts("  prof [show|reset|trace]  profiler counters");
    puts("  policy [baseline|vector-aware]");
    puts("  bench | hpc | schedcmp");
    puts("  exit                refused for pid 1");
    return;
  }

  if (util_str_eq(topic, "run")) {
    puts("usage: run <prog> [args...]");
  } else if (util_str_eq(topic, "wait")) {
    puts("usage: wait [pid]");
  } else if (util_str_eq(topic, "kill")) {
    puts("usage: kill <pid>");
  } else if (util_str_eq(topic, "ls")) {
    puts("usage: ls [path]");
  } else if (util_str_eq(topic, "cd")) {
    puts("usage: cd <path>");
  } else if (util_str_eq(topic, "cat")) {
    puts("usage: cat <file>");
  } else if (util_str_eq(topic, "write")) {
    puts("usage: write <file> <text...>");
  } else if (util_str_eq(topic, "touch")) {
    puts("usage: touch <file>");
  } else if (util_str_eq(topic, "rm")) {
    puts("usage: rm <file>");
  } else if (util_str_eq(topic, "mkdir")) {
    puts("usage: mkdir <dir>");
  } else if (util_str_eq(topic, "stats")) {
    puts("usage: stats [show|reset]");
  } else if (util_str_eq(topic, "prof")) {
    puts("usage: prof [show|reset|trace]");
  } else if (util_str_eq(topic, "policy")) {
    puts("usage: policy [baseline|vector-aware]");
  } else {
    printf("no help for '%s'\n", topic);
  }
}

static void print_prompt(void) {
  char cwd[MEMFS_PATH_MAX];

  if (getcwd(cwd, sizeof(cwd)) != 0) {
    cwd[0] = '/';
    cwd[1] = '\0';
  }
  printf("[%s] musepi$ ", cwd);
}

static void shell_cmd_ps(void) {
  struct proc_info infos[MAX_TASKS];
  int count = ps(infos, MAX_TASKS);

  if (count < 0) {
    puts("ps failed");
    return;
  }
  puts("pid  ppid state   prio flags exit name");
  for (int i = 0; i < count; i++) {
    printf("%-4d %-4d %-7s %-4d 0x%02x %-4d %s\n", infos[i].pid,
           infos[i].ppid, shell_state_name(infos[i].state), infos[i].priority,
           infos[i].flags, infos[i].exit_status, infos[i].name);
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
    printf("ls: cannot open '%s'\n", target);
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
  int saw_output = 0;
  char last_ch = '\0';

  if (path == NULL) {
    shell_print_usage("cat");
    return;
  }
  fd = open(path, O_RDONLY);
  if (fd < 0) {
    printf("cat: cannot open '%s'\n", path);
    return;
  }
  while ((n = read(fd, buf, sizeof(buf))) > 0) {
    saw_output = 1;
    last_ch = buf[n - 1];
    (void)write(1, buf, (unsigned int)n);
  }
  (void)close(fd);
  if (saw_output && last_ch != '\n') {
    (void)write(1, "\n", 1U);
  }
  if (n < 0) {
    printf("cat: read error '%s'\n", path);
  }
}

static void shell_cmd_write(const char *path, int argc, char *argv[]) {
  int fd;

  if (path == NULL) {
    shell_print_usage("write");
    return;
  }
  fd = open(path, O_CREATE | O_TRUNC | O_WRONLY);
  if (fd < 0) {
    printf("write: cannot open '%s'\n", path);
    return;
  }
  for (int i = 0; i < argc; i++) {
    if (i != 0) {
      (void)write(fd, " ", 1U);
    }
    (void)write(fd, argv[i], (unsigned int)util_str_len(argv[i]));
  }
  (void)close(fd);
}

static void shell_cmd_run_program(const char *prog, int argc, char *argv[]) {
  int pid;

  if (prog == NULL) {
    shell_print_usage("run");
    return;
  }
  pid = spawn(prog, argc, (const char *const *)argv);
  if (pid < 0) {
    printf("run: spawn failed for '%s'\n", prog);
    return;
  }
  printf("spawned pid=%d program=%s\n", pid, prog);
}

