#include "task_runtime.h"
#include "user_api.h"

static int shell_arg_is(char **argv, int argc, int index,
                        const char *expected) {
  return index < argc && util_str_eq(argv[index], expected);
}

static void shell_copy_text(char *dst, unsigned int cap, unsigned int *pos,
                            const char *src) {
  unsigned int cursor = pos != NULL ? *pos : 0U;
  unsigned int i = 0U;

  if (dst == NULL || cap == 0U || pos == NULL || src == NULL) {
    return;
  }

  while (src[i] != '\0' && cursor + 1U < cap) {
    dst[cursor++] = src[i++];
  }
  dst[cursor] = '\0';
  *pos = cursor;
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

static void build_prompt(char *buf, unsigned int cap) {
  char cwd[MEMFS_PATH_MAX];
  unsigned int pos = 0U;

  if (buf == NULL || cap == 0U) {
    return;
  }
  if (getcwd(cwd, sizeof(cwd)) != 0) {
    cwd[0] = '/';
    cwd[1] = '\0';
  }
  buf[0] = '\0';
  shell_copy_text(buf, cap, &pos, "[");
  shell_copy_text(buf, cap, &pos, cwd);
  shell_copy_text(buf, cap, &pos, "] musepi$ ");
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
    printf("%-4d %-4d %-7s %-4d 0x%02x %-4d %s\n", infos[i].pid, infos[i].ppid,
           shell_state_name(infos[i].state), infos[i].priority, infos[i].flags,
           infos[i].exit_status, infos[i].name);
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

static void shell_show_banner(void) {
  puts("MusePi shell ready");
  puts("type 'help' for commands");
  puts(
      "editing: Backspace, Ctrl-U clear line, Ctrl-W erase word, Ctrl-L clear");
}

static void task_shell(void) {
  char line[128];
  char prompt[MEMFS_PATH_MAX + 16];
  char *argv[PROC_MAX_ARGS];

  shell_show_banner();
  while (1) {
    int argc;

    build_prompt(prompt, sizeof(prompt));
    if (read_line(prompt, line, sizeof(line)) < 0) {
      puts("read error");
      continue;
    }
    argc = parse_words(line, argv, PROC_MAX_ARGS);
    if (argc == 0) {
      continue;
    }

    if (util_str_eq(argv[0], "help")) {
      shell_print_usage(argc > 1 ? argv[1] : NULL);
    } else if (util_str_eq(argv[0], "ps")) {
      shell_cmd_ps();
    } else if (util_str_eq(argv[0], "pwd")) {
      shell_cmd_pwd();
    } else if (util_str_eq(argv[0], "ls")) {
      shell_cmd_ls(argc > 1 ? argv[1] : NULL);
    } else if (util_str_eq(argv[0], "cd")) {
      if (argc < 2) {
        shell_print_usage("cd");
      } else if (chdir(argv[1]) != 0) {
        printf("cd: cannot enter '%s'\n", argv[1]);
      }
    } else if (util_str_eq(argv[0], "mkdir")) {
      if (argc < 2) {
        shell_print_usage("mkdir");
      } else if (mkdir(argv[1]) != 0) {
        printf("mkdir: failed for '%s'\n", argv[1]);
      }
    } else if (util_str_eq(argv[0], "rm")) {
      if (argc < 2) {
        shell_print_usage("rm");
      } else if (unlink(argv[1]) != 0) {
        printf("rm: failed for '%s'\n", argv[1]);
      }
    } else if (util_str_eq(argv[0], "touch")) {
      int fd = argc < 2 ? -1 : open(argv[1], O_CREATE | O_WRONLY);
      if (argc < 2) {
        shell_print_usage("touch");
      } else if (fd < 0) {
        printf("touch: failed for '%s'\n", argv[1]);
      } else {
        (void)close(fd);
      }
    } else if (util_str_eq(argv[0], "cat")) {
      shell_cmd_cat(argc > 1 ? argv[1] : NULL);
    } else if (util_str_eq(argv[0], "write")) {
      shell_cmd_write(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                      argc > 2 ? &argv[2] : NULL);
    } else if (util_str_eq(argv[0], "clear")) {
      (void)write(1, "\033[2J\033[H", 7U);
    } else if (util_str_eq(argv[0], "stats")) {
      if (shell_arg_is(argv, argc, 1, "reset")) {
        (void)stats_reset();
        puts("stats reset");
      } else if (shell_arg_is(argv, argc, 1, "show") || argc == 1) {
        (void)stats_dump();
      } else {
        shell_print_usage("stats");
      }
    } else if (util_str_eq(argv[0], "prof")) {
      if (shell_arg_is(argv, argc, 1, "reset")) {
        (void)prof_reset_user();
        puts("prof reset");
      } else if (shell_arg_is(argv, argc, 1, "trace")) {
        (void)prof_dump_user(1);
      } else if (shell_arg_is(argv, argc, 1, "show") || argc == 1) {
        (void)prof_dump_user(0);
      } else {
        shell_print_usage("prof");
      }
    } else if (util_str_eq(argv[0], "policy")) {
      if (argc == 1) {
        printf("policy=%s\n",
               sched_policy_name((enum sched_policy)hpc_get_policy()));
      } else if (util_str_eq(argv[1], "vector-aware") ||
                 util_str_eq(argv[1], "baseline")) {
        (void)hpc_set_policy(util_str_eq(argv[1], "vector-aware")
                                 ? (int)SCHED_POLICY_VECTOR_AWARE
                                 : (int)SCHED_POLICY_BASELINE);
        printf("policy=%s\n",
               sched_policy_name((enum sched_policy)hpc_get_policy()));
      } else {
        shell_print_usage("policy");
      }
    } else if (util_str_eq(argv[0], "run")) {
      shell_cmd_run_program(argc > 1 ? argv[1] : NULL, argc > 2 ? argc - 2 : 0,
                            argc > 2 ? &argv[2] : NULL);
    } else if (util_str_eq(argv[0], "wait")) {
      int status = 0;
      int target = argc > 1 ? util_parse_int(argv[1]) : -1;
      int pid = waitpid(target, &status);

      if (pid < 0) {
        puts("wait failed");
      } else {
        printf("wait pid=%d status=%d\n", pid, status);
      }
    } else if (util_str_eq(argv[0], "kill")) {
      if (argc < 2) {
        shell_print_usage("kill");
      } else if (kill(util_parse_int(argv[1])) != 0) {
        printf("kill: failed for pid=%d\n", util_parse_int(argv[1]));
      }
    } else if (util_str_eq(argv[0], "bench")) {
      shell_cmd_run_program("/bin/bench", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (util_str_eq(argv[0], "hpc")) {
      shell_cmd_run_program("/bin/hpc", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (util_str_eq(argv[0], "schedcmp")) {
      shell_cmd_run_program("/bin/schedcmp", argc > 1 ? argc - 1 : 0,
                            argc > 1 ? &argv[1] : NULL);
    } else if (util_str_eq(argv[0], "exit")) {
      puts("pid 1 cannot exit");
    } else {
      printf("unknown command: %s\n", argv[0]);
      puts("type 'help' to list commands");
    }
  }
}

void shell_start(void) {
  if (proc_spawn_init_task(task_shell, "shell", TASK_CMD_PRIORITY,
                           TASK_FLAG_FOREGROUND, 0, NULL) < 0) {
    panic("spawn shell init failed");
  }
}
