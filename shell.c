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

static void shell_cmd_write(const char *path, int argc, char *argv[]) {
  int fd;

  if (path == NULL) {
    puts("write: missing file");
    return;
  }
  fd = open(path, O_CREATE | O_TRUNC | O_WRONLY);
  if (fd < 0) {
    puts("write failed");
    return;
  }
  for (int i = 0; i < argc; i++) {
    if (i != 0) {
      (void)write(fd, " ", 1U);
    }
    (void)write(fd, argv[i], (unsigned int)shell_str_len(argv[i]));
  }
  (void)close(fd);
}

static void shell_cmd_run_program(const char *prog, int argc, char *argv[]) {
  int pid;

  if (prog == NULL) {
    puts("run: missing program");
    return;
  }
  pid = spawn(prog, argc, (const char *const *)argv);
  if (pid < 0) {
    puts("spawn failed");
    return;
  }
  printf("pid=%d\n", pid);
}

static void task_shell(void) {
  char line[128];
  char *argv[PROC_MAX_ARGS];

  (void)proc_register_current("shell", TASK_FLAG_FOREGROUND);
  puts("MusePi shell ready");
  while (1) {
    int argc;

    print_prompt();
    if (read_line(line, sizeof(line)) < 0) {
      puts("read error");
      continue;
    }
    argc = parse_words(line, argv, PROC_MAX_ARGS);
    if (argc == 0) {
      continue;
    }

    if (shell_str_eq(argv[0], "help")) {
      shell_cmd_help();
    } else if (shell_str_eq(argv[0], "ps")) {
      shell_cmd_ps();
    } else if (shell_str_eq(argv[0], "pwd")) {
      shell_cmd_pwd();
    } else if (shell_str_eq(argv[0], "ls")) {
      shell_cmd_ls(argc > 1 ? argv[1] : NULL);
    } else if (shell_str_eq(argv[0], "cd")) {
      if (argc < 2 || chdir(argv[1]) != 0) {
        puts("cd failed");
      }
    } else if (shell_str_eq(argv[0], "mkdir")) {
      if (argc < 2 || mkdir(argv[1]) != 0) {
        puts("mkdir failed");
      }
    } else if (shell_str_eq(argv[0], "rm")) {
      if (argc < 2 || unlink(argv[1]) != 0) {
        puts("rm failed");
      }
    } else if (shell_str_eq(argv[0], "touch")) {
      int fd = argc < 2 ? -1 : open(argv[1], O_CREATE | O_WRONLY);
      if (fd < 0) {
        puts("touch failed");
      } else {
        (void)close(fd);
      }
    } else if (shell_str_eq(argv[0], "cat")) {
      shell_cmd_cat(argc > 1 ? argv[1] : NULL);
    } else if (shell_str_eq(argv[0], "write")) {
      shell_cmd_write(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                      argc > 2 ? &argv[2] : NULL);
    } else if (shell_str_eq(argv[0], "clear")) {
      (void)write(1, "\033[2J\033[H", 7U);
    } else if (shell_str_eq(argv[0], "stats")) {
      if (argc > 1 && shell_str_eq(argv[1], "reset")) {
        (void)stats_reset();
      } else {
        (void)stats_dump();
      }
    } else if (shell_str_eq(argv[0], "policy")) {
      if (argc > 1) {
        (void)hpc_set_policy(shell_str_eq(argv[1], "vector-aware")
                                 ? (int)SCHED_POLICY_VECTOR_AWARE
                                 : (int)SCHED_POLICY_BASELINE);
      }
      printf("policy=%s\n", sched_policy_name((enum sched_policy)hpc_get_policy()));
    } else if (shell_str_eq(argv[0], "run")) {
      shell_cmd_run_program(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                            argc > 2 ? &argv[2] : NULL);
    } else if (shell_str_eq(argv[0], "wait")) {
      int status = 0;
      int target = argc > 1 ? shell_parse_int(argv[1]) : -1;
      int pid = waitpid(target, &status);

      if (pid < 0) {
        puts("wait failed");
      } else {
        printf("wait pid=%d status=%d\n", pid, status);
      }
    } else if (shell_str_eq(argv[0], "kill")) {
      if (argc < 2 || kill(shell_parse_int(argv[1])) != 0) {
        puts("kill failed");
      }
    } else if (shell_str_eq(argv[0], "bench")) {
      shell_cmd_run_program("bench", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (shell_str_eq(argv[0], "hpc")) {
      shell_cmd_run_program("hpc", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (shell_str_eq(argv[0], "schedcmp")) {
      shell_cmd_run_program("schedcmp", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (shell_str_eq(argv[0], "exit")) {
      puts("pid 1 cannot exit");
    } else {
      puts("unknown command");
    }
  }
}

void shell_start(void) {
  user_runtime_create_task_or_panic(task_shell, TASK_CMD_PRIORITY,
                                    TASK_FLAG_FOREGROUND);
}
