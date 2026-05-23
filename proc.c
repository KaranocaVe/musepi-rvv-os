#include "os.h"

struct proc_fd {
  int type;
  int inode_index;
  int offset;
  int flags;
};

struct proc_entry {
  int used;
  int pid;
  int ppid;
  int task_index;
  int exit_status;
  int kill_pending;
  int wait_target_pid;
  int wait_result_pid;
  int wait_result_status;
  int cwd_inode;
  void *image_allocation;
  int argc;
  char argv[PROC_ARG_BYTES];
  int argv_offsets[PROC_MAX_ARGS];
  char name[PROC_NAME_MAX];
  struct proc_fd fds[PROC_MAX_FDS];
};

static struct proc_entry g_procs[MAX_TASKS];
static int g_task_to_proc[MAX_TASKS];
static int g_next_pid = 1;

static void proc_zero(void *ptr, size_t size) {
  uint8_t *bytes = (uint8_t *)ptr;

  for (size_t i = 0; i < size; i++) {
    bytes[i] = 0;
  }
}

static void proc_copy_name(char *dst, const char *src) {
  int i = 0;

  if (dst == NULL) {
    return;
  }
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }
  while (src[i] != '\0' && i < PROC_NAME_MAX - 1) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static int proc_str_len(const char *s) {
  int len = 0;

  if (s == NULL) {
    return 0;
  }
  while (s[len] != '\0') {
    len++;
  }
  return len;
}

static uint32_t proc_min_u32(uint32_t lhs, uint32_t rhs) {
  return lhs < rhs ? lhs : rhs;
}

static int proc_program_flags_from_image_flags(uint16_t image_flags) {
  uint32_t task_flags = 0U;

  if ((image_flags & PROG_IMAGE_FLAG_VECTOR) != 0U) {
    task_flags |= TASK_FLAG_VECTOR;
  }
  if ((image_flags & PROG_IMAGE_FLAG_COMPUTE_BOUND) != 0U) {
    task_flags |= TASK_FLAG_COMPUTE_BOUND;
  }
  if ((image_flags & PROG_IMAGE_FLAG_MEMORY_BOUND) != 0U) {
    task_flags |= TASK_FLAG_MEMORY_BOUND;
  }

  return (int)task_flags;
}

static int proc_validate_program_image(const struct prog_image_header *header,
                                       uint32_t file_size) {
  if (header == NULL) {
    return -1;
  }
  if (header->magic != PROG_IMAGE_MAGIC ||
      header->version != PROG_IMAGE_VERSION) {
    return -1;
  }
  if (header->image_size == 0U || header->memory_size < header->image_size) {
    return -1;
  }
  if (sizeof(*header) + header->image_size > file_size ||
      header->entry_offset >= header->image_size) {
    return -1;
  }
  return 0;
}

static int proc_is_shell_name(const char *name) {
  return name != NULL && name[0] == 's' && name[1] == 'h' &&
         name[2] == 'e' && name[3] == 'l' && name[4] == 'l' &&
         name[5] == '\0';
}

static int proc_alloc_pid(void) {
  int pid = g_next_pid++;

  if (pid <= 0) {
    g_next_pid = 2;
    pid = 1;
  }
  return pid;
}

static int proc_find_free_index(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used) {
      return i;
    }
  }
  return -1;
}

static int proc_find_index_by_pid(int pid) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (g_procs[i].used && g_procs[i].pid == pid) {
      return i;
    }
  }
  return -1;
}

static int proc_index_for_task(int task_index) {
  if (task_index < 0 || task_index >= MAX_TASKS) {
    return -1;
  }
  return g_task_to_proc[task_index];
}

static int proc_index_for_current(void) {
  return proc_index_for_task(sched_current_task_index());
}

static void proc_init_stdio(struct proc_entry *proc, uint32_t flags) {
  if (proc == NULL) {
    return;
  }

  proc->fds[0].type =
      (flags & TASK_FLAG_FOREGROUND) != 0U ? PROC_FD_STDIN : PROC_FD_NONE;
  proc->fds[1].type = PROC_FD_STDOUT;
  proc->fds[2].type = PROC_FD_STDERR;
}

static int proc_copy_argv(struct proc_entry *proc, int argc,
                          const char *const argv[]) {
  int write_pos = 0;

  if (proc == NULL || argc < 0) {
    return -1;
  }

  proc->argc = 0;
  for (int i = 0; i < PROC_MAX_ARGS; i++) {
    proc->argv_offsets[i] = -1;
  }

  if (argc > PROC_MAX_ARGS) {
    argc = PROC_MAX_ARGS;
  }

  for (int i = 0; i < argc; i++) {
    int len;

    if (argv == NULL || argv[i] == NULL) {
      continue;
    }
    len = proc_str_len(argv[i]) + 1;
    if (write_pos + len > PROC_ARG_BYTES) {
      return -1;
    }
    proc->argv_offsets[proc->argc] = write_pos;
    for (int j = 0; j < len; j++) {
      proc->argv[write_pos + j] = argv[i][j];
    }
    write_pos += len;
    proc->argc++;
  }

  return 0;
}

static void proc_close_all_fds(struct proc_entry *proc) {
  if (proc == NULL) {
    return;
  }
  for (int fd = 0; fd < PROC_MAX_FDS; fd++) {
    proc_zero(&proc->fds[fd], sizeof(proc->fds[fd]));
  }
}

static void proc_release_slot(int proc_index, int reap_task_slot) {
  int task_index;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }

  task_index = g_procs[proc_index].task_index;
  proc_close_all_fds(&g_procs[proc_index]);
  if (g_procs[proc_index].image_allocation != NULL) {
    kfree(g_procs[proc_index].image_allocation);
    g_procs[proc_index].image_allocation = NULL;
  }
  proc_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  if (task_index >= 0 && task_index < MAX_TASKS) {
    g_task_to_proc[task_index] = -1;
    if (reap_task_slot && sched_task_state(task_index) != PROC_STATE_UNUSED) {
      (void)sched_reap_task(task_index);
    }
  }
}

static int proc_reap_zombie_index(int proc_index, int *status) {
  int pid;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return -1;
  }
  if (sched_task_state(g_procs[proc_index].task_index) != PROC_STATE_ZOMBIE) {
    return -1;
  }

  pid = g_procs[proc_index].pid;
  if (status != NULL) {
    *status = g_procs[proc_index].exit_status;
  }
  proc_release_slot(proc_index, 1);
  return pid;
}

static int proc_waitpid_block_current(int proc_index, int target_pid) {
  int task_index;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return -1;
  }

  task_index = g_procs[proc_index].task_index;
  g_procs[proc_index].wait_target_pid = target_pid;
  g_procs[proc_index].wait_result_pid = 0;
  g_procs[proc_index].wait_result_status = 0;
  if (sched_set_task_state(task_index, PROC_STATE_BLOCKED) != 0) {
    g_procs[proc_index].wait_target_pid = 0;
    return -1;
  }

  // schedule() 不会返回到当前这条内核调用链；被唤醒后会从同一条 ecall
  // 重新陷入，再次进入 waitpid() 并完成实际回收。
  schedule();
  panic("waitpid block resumed unexpectedly");
  return -1;
}

static void proc_notify_waiter_on_exit(int child_pid, int parent_pid,
                                       int exit_status) {
  int parent_index = proc_find_index_by_pid(parent_pid);

  if (parent_index < 0 || !g_procs[parent_index].used) {
    return;
  }

  if (g_procs[parent_index].wait_target_pid == -1 ||
      g_procs[parent_index].wait_target_pid == child_pid) {
    g_procs[parent_index].wait_result_pid = child_pid;
    g_procs[parent_index].wait_result_status = exit_status;
    g_procs[parent_index].wait_target_pid = 0;
    if (sched_task_state(g_procs[parent_index].task_index) ==
        PROC_STATE_BLOCKED) {
      (void)sched_wake_task(g_procs[parent_index].task_index);
    }
  }
}

static void proc_reparent_children(int from_pid, int to_pid) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (g_procs[i].used && g_procs[i].ppid == from_pid) {
      g_procs[i].ppid = to_pid;
    }
  }
}

void proc_init(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
    proc_zero(&g_procs[i], sizeof(g_procs[i]));
    g_task_to_proc[i] = -1;
  }
  g_next_pid = 1;
}

void proc_init_hart(void) {}

int proc_register_current(const char *name, uint32_t flags) {
  int task_index = sched_current_task_index();
  int proc_index;

  if (task_index < 0 || task_index >= MAX_TASKS) {
    return -1;
  }

  proc_index = g_task_to_proc[task_index];
  if (proc_index >= 0 && proc_index < MAX_TASKS && g_procs[proc_index].used) {
    return g_procs[proc_index].pid;
  }

  proc_index = proc_find_free_index();
  if (proc_index < 0) {
    return -1;
  }

  proc_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  g_procs[proc_index].used = 1;
  g_procs[proc_index].pid = proc_alloc_pid();
  g_procs[proc_index].ppid = 0;
  g_procs[proc_index].task_index = task_index;
  g_procs[proc_index].cwd_inode = 0;
  g_procs[proc_index].wait_target_pid = 0;
  proc_copy_name(g_procs[proc_index].name, name);
  proc_init_stdio(&g_procs[proc_index], flags);

  if (proc_is_shell_name(name)) {
    g_procs[proc_index].pid = 1;
    if (g_next_pid < 2) {
      g_next_pid = 2;
    }
  }

  g_task_to_proc[task_index] = proc_index;
  return g_procs[proc_index].pid;
}

int proc_spawn(task_entry_t entry, const char *name, uint32_t priority,
               uint32_t flags, int parent_pid, int argc,
               const char *const argv[]) {
  int task_index;
  int proc_index;

  task_index = task_create_slot_with_flags(entry, priority, flags);
  if (task_index < 0) {
    return -1;
  }

  proc_index = proc_find_free_index();
  if (proc_index < 0) {
    (void)sched_reap_task(task_index);
    return -1;
  }

  proc_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  g_procs[proc_index].used = 1;
  g_procs[proc_index].pid = proc_alloc_pid();
  g_procs[proc_index].ppid = parent_pid > 0 ? parent_pid : 1;
  g_procs[proc_index].task_index = task_index;
  g_procs[proc_index].cwd_inode = 0;
  g_procs[proc_index].wait_target_pid = 0;
  proc_copy_name(g_procs[proc_index].name, name);

  if (proc_copy_argv(&g_procs[proc_index], argc, argv) != 0) {
    proc_release_slot(proc_index, 1);
    return -1;
  }

  if (parent_pid > 0) {
    int parent_index = proc_find_index_by_pid(parent_pid);

    if (parent_index >= 0 && g_procs[parent_index].used) {
      g_procs[proc_index].cwd_inode = g_procs[parent_index].cwd_inode;
    }
  }

  proc_init_stdio(&g_procs[proc_index], flags);
  g_task_to_proc[task_index] = proc_index;
  return g_procs[proc_index].pid;
}

int proc_spawn_image(const char *path, const char *name, uint32_t priority,
                     uint32_t flags, int parent_pid, int argc,
                     const char *const argv[]) {
  char header_buf[sizeof(struct prog_image_header)];
  struct prog_image_header header;
  char *image_allocation = NULL;
  struct stat st;
  int current_proc_index;
  int cwd_inode = 0;
  int fd;
  int task_index;
  int proc_index;
  int file_size;

  if (path == NULL || name == NULL) {
    return -1;
  }

  current_proc_index = proc_index_for_current();
  if (current_proc_index >= 0 && g_procs[current_proc_index].used) {
    cwd_inode = g_procs[current_proc_index].cwd_inode;
  }

  if (memfs_stat_at(cwd_inode, path, &st) != 0 || st.type != MEMFS_TYPE_FILE ||
      st.size < 0) {
    return -1;
  }

  fd = proc_fd_open(path, O_RDONLY);
  if (fd < 0) {
    return -1;
  }

  file_size = proc_fd_read(fd, header_buf, sizeof(header_buf));
  if (file_size != (int)sizeof(header)) {
    (void)proc_fd_close(fd);
    return -1;
  }
  for (size_t i = 0; i < sizeof(header); i++) {
    ((uint8_t *)&header)[i] = (uint8_t)header_buf[i];
  }
  file_size = st.size;
  if (proc_validate_program_image(&header, (uint32_t)file_size) != 0) {
    (void)proc_fd_close(fd);
    return -1;
  }

  image_allocation = kmalloc((size_t)header.memory_size);
  if (image_allocation == NULL) {
    (void)proc_fd_close(fd);
    return -1;
  }
  for (uint32_t i = 0; i < header.memory_size; i++) {
    image_allocation[i] = 0;
  }

  {
    uint32_t total = 0U;

    if (proc_fd_lseek(fd, (int)sizeof(header), SEEK_SET) < 0) {
      (void)proc_fd_close(fd);
      kfree(image_allocation);
      return -1;
    }
    while (total < header.image_size) {
      int n = proc_fd_read(fd, &image_allocation[total],
                           proc_min_u32(128U, header.image_size - total));

      if (n <= 0) {
        (void)proc_fd_close(fd);
        kfree(image_allocation);
        return -1;
      }
      total += (uint32_t)n;
    }
    (void)proc_fd_close(fd);
  }

  asm volatile("fence.i" ::: "memory");

  task_index = task_create_slot_from_pc((reg_t)(image_allocation + header.entry_offset),
                                        priority,
                                        flags | (uint32_t)proc_program_flags_from_image_flags(header.flags));
  if (task_index < 0) {
    kfree(image_allocation);
    return -1;
  }

  proc_index = proc_find_free_index();
  if (proc_index < 0) {
    (void)sched_reap_task(task_index);
    kfree(image_allocation);
    return -1;
  }

  proc_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  g_procs[proc_index].used = 1;
  g_procs[proc_index].pid = proc_alloc_pid();
  g_procs[proc_index].ppid = parent_pid > 0 ? parent_pid : 1;
  g_procs[proc_index].task_index = task_index;
  g_procs[proc_index].cwd_inode = 0;
  g_procs[proc_index].wait_target_pid = 0;
  g_procs[proc_index].image_allocation = image_allocation;
  proc_copy_name(g_procs[proc_index].name, name);

  if (proc_copy_argv(&g_procs[proc_index], argc, argv) != 0) {
    proc_release_slot(proc_index, 1);
    return -1;
  }

  if (parent_pid > 0) {
    int parent_index = proc_find_index_by_pid(parent_pid);

    if (parent_index >= 0 && g_procs[parent_index].used) {
      g_procs[proc_index].cwd_inode = g_procs[parent_index].cwd_inode;
    }
  }

  proc_init_stdio(&g_procs[proc_index], flags);
  g_task_to_proc[task_index] = proc_index;
  return g_procs[proc_index].pid;
}

void proc_set_task_image_owned(int task_index, void *image_allocation) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }

  g_procs[proc_index].image_allocation = image_allocation;
}

void proc_task_bootstrap(int task_index) { (void)task_index; }

void proc_task_return(void) { proc_exit_current(0); }

void proc_on_task_run(int task_index) { (void)task_index; }

void proc_on_task_stop(int task_index) { (void)task_index; }

int proc_prepare_schedule(int hart, int previous_task_index) {
  (void)hart;
  proc_maybe_reap_killed_locked(previous_task_index);
  return 0;
}

void proc_on_task_exit(int task_index, int exit_status) {
  int proc_index = proc_index_for_task(task_index);
  int exiting_pid;
  int parent_pid;

  if (task_index < 0 || task_index >= MAX_TASKS) {
    return;
  }

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    (void)sched_reap_task(task_index);
    return;
  }

  if (sched_task_state(task_index) == PROC_STATE_ZOMBIE) {
    return;
  }

  exiting_pid = g_procs[proc_index].pid;
  parent_pid = g_procs[proc_index].ppid;
  g_procs[proc_index].exit_status = exit_status;
  g_procs[proc_index].kill_pending = 0;
  proc_close_all_fds(&g_procs[proc_index]);
  (void)sched_set_task_state(task_index, PROC_STATE_ZOMBIE);
  proc_notify_waiter_on_exit(exiting_pid, parent_pid, exit_status);
  proc_reparent_children(exiting_pid, 1);
}

int proc_current_pid(void) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return 1;
  }
  return g_procs[proc_index].pid;
}

int proc_current_ppid(void) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return 0;
  }
  return g_procs[proc_index].ppid;
}

int proc_current_task_index(void) {
  return sched_current_task_index();
}

int proc_current_is_foreground(void) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return 0;
  }
  return g_procs[proc_index].fds[0].type == PROC_FD_STDIN;
}

int proc_current_argc(void) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return -1;
  }
  return g_procs[proc_index].argc;
}

int proc_current_getarg(int index, char *buf, uint32_t cap) {
  int proc_index = proc_index_for_current();
  int arg_offset;
  int i = 0;

  if (proc_index < 0 || buf == NULL || cap == 0U || index < 0 ||
      index >= g_procs[proc_index].argc) {
    return -1;
  }

  arg_offset = g_procs[proc_index].argv_offsets[index];
  if (arg_offset < 0 || arg_offset >= PROC_ARG_BYTES) {
    return -1;
  }

  while ((uint32_t)i + 1U < cap &&
         g_procs[proc_index].argv[arg_offset + i] != '\0') {
    buf[i] = g_procs[proc_index].argv[arg_offset + i];
    i++;
  }
  buf[i] = '\0';
  return 0;
}

int proc_waitpid(int pid, int *status) {
  int proc_index = proc_index_for_current();
  int self_pid;
  int matched_child_pid = -1;

  if (proc_index < 0 || (pid == 0 || pid < -1)) {
    return -1;
  }

  self_pid = g_procs[proc_index].pid;
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].ppid != self_pid) {
      continue;
    }
    if (pid != -1 && g_procs[i].pid != pid) {
      continue;
    }
    if (sched_task_state(g_procs[i].task_index) == PROC_STATE_ZOMBIE) {
      g_procs[proc_index].wait_target_pid = 0;
      g_procs[proc_index].wait_result_pid = 0;
      g_procs[proc_index].wait_result_status = 0;
      return proc_reap_zombie_index(i, status);
    }
    matched_child_pid = g_procs[i].pid;
  }

  if (matched_child_pid < 0) {
    g_procs[proc_index].wait_target_pid = 0;
    g_procs[proc_index].wait_result_pid = 0;
    g_procs[proc_index].wait_result_status = 0;
    return -1;
  }

  return proc_waitpid_block_current(proc_index, pid);
}

int proc_kill(int pid) {
  int proc_index = proc_find_index_by_pid(pid);
  int task_index;
  int state;

  if (pid <= 0 || pid == 1 || proc_index < 0 || !g_procs[proc_index].used) {
    return -1;
  }

  task_index = g_procs[proc_index].task_index;
  state = sched_task_state(task_index);
  if (state == PROC_STATE_ZOMBIE || state == PROC_STATE_UNUSED) {
    return 0;
  }

  g_procs[proc_index].kill_pending = 1;
  if (state == PROC_STATE_READY || state == PROC_STATE_BLOCKED) {
    proc_on_task_exit(task_index, -1);
  }
  return 0;
}

void proc_exit_current(int status) {
  int task_index = proc_current_task_index();

  if (task_index < 0) {
    panic("proc_exit_current without current task");
  }

  proc_on_task_exit(task_index, status);
  schedule();
  panic("proc_exit_current resumed unexpectedly");
}

int proc_list(struct proc_info *buf, int max_count) {
  int count = 0;

  if (buf == NULL || max_count <= 0) {
    return -1;
  }

  for (int i = 0; i < MAX_TASKS && count < max_count; i++) {
    if (!g_procs[i].used) {
      continue;
    }
    buf[count].pid = g_procs[i].pid;
    buf[count].ppid = g_procs[i].ppid;
    buf[count].state = sched_task_state(g_procs[i].task_index);
    buf[count].priority = sched_task_priority(g_procs[i].task_index);
    buf[count].flags = sched_task_flags(g_procs[i].task_index);
    buf[count].exit_status = g_procs[i].exit_status;
    proc_copy_name(buf[count].name, g_procs[i].name);
    count++;
  }

  return count;
}

static int proc_alloc_fd(struct proc_entry *proc) {
  for (int fd = 3; fd < PROC_MAX_FDS; fd++) {
    if (proc->fds[fd].type == PROC_FD_NONE) {
      return fd;
    }
  }
  return -1;
}

int proc_fd_read(int fd, char *buf, uint32_t count) {
  int proc_index = proc_index_for_current();
  struct proc_fd *entry;

  if (proc_index < 0 && fd == 0) {
    if (!task_current_is_foreground()) {
      return -1;
    }
    return uart_read(buf, count);
  }
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    return -1;
  }

  entry = &g_procs[proc_index].fds[fd];
  switch (entry->type) {
  case PROC_FD_STDIN:
    return uart_read(buf, count);
  case PROC_FD_MEMFS:
    if (memfs_is_dir(entry->inode_index)) {
      return -1;
    }
    return memfs_file_read(entry->inode_index, &entry->offset, buf, count);
  default:
    return -1;
  }
}

int proc_fd_write(int fd, const char *buf, uint32_t count) {
  int proc_index = proc_index_for_current();
  struct proc_fd *entry;

  if (proc_index < 0 && (fd == 1 || fd == 2)) {
    uint32_t written = 0;

    console_acquire();
    for (written = 0; written < count; written++) {
      uart_putc_raw(buf[written]);
    }
    console_release();
    return (int)written;
  }
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    return -1;
  }

  entry = &g_procs[proc_index].fds[fd];
  switch (entry->type) {
  case PROC_FD_STDOUT:
  case PROC_FD_STDERR: {
    uint32_t written = 0;

    console_acquire();
    for (written = 0; written < count; written++) {
      uart_putc_raw(buf[written]);
    }
    console_release();
    return (int)written;
  }
  case PROC_FD_MEMFS:
    if (memfs_is_dir(entry->inode_index)) {
      return -1;
    }
    return memfs_file_write(entry->inode_index, &entry->offset, buf, count,
                            0);
  default:
    return -1;
  }
}

int proc_fd_open(const char *path, int flags) {
  int proc_index = proc_index_for_current();
  int inode_index;
  int fd;

  if (proc_index < 0 || path == NULL) {
    return -1;
  }

  inode_index = memfs_open_at(g_procs[proc_index].cwd_inode, path, flags);
  if (inode_index < 0) {
    return -1;
  }

  fd = proc_alloc_fd(&g_procs[proc_index]);
  if (fd < 0) {
    return -1;
  }

  g_procs[proc_index].fds[fd].type = PROC_FD_MEMFS;
  g_procs[proc_index].fds[fd].inode_index = inode_index;
  g_procs[proc_index].fds[fd].offset = 0;
  g_procs[proc_index].fds[fd].flags = flags;
  return fd;
}

int proc_fd_close(int fd) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0 || fd < 3 || fd >= PROC_MAX_FDS) {
    return -1;
  }

  proc_zero(&g_procs[proc_index].fds[fd], sizeof(g_procs[proc_index].fds[fd]));
  return 0;
}

int proc_fd_lseek(int fd, int offset, int whence) {
  int proc_index = proc_index_for_current();
  struct proc_fd *entry;
  struct stat st;
  int base = 0;

  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    return -1;
  }

  entry = &g_procs[proc_index].fds[fd];
  if (entry->type != PROC_FD_MEMFS || memfs_is_dir(entry->inode_index) ||
      memfs_stat_inode(entry->inode_index, &st) != 0) {
    return -1;
  }

  switch (whence) {
  case SEEK_SET:
    base = 0;
    break;
  case SEEK_CUR:
    base = entry->offset;
    break;
  case SEEK_END:
    base = st.size;
    break;
  default:
    return -1;
  }

  entry->offset = base + offset;
  if (entry->offset < 0) {
    entry->offset = 0;
  }
  return entry->offset;
}

int proc_fd_readdir(int fd, struct dirent *out) {
  int proc_index = proc_index_for_current();
  struct proc_fd *entry;

  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS || out == NULL) {
    return -1;
  }

  entry = &g_procs[proc_index].fds[fd];
  if (entry->type != PROC_FD_MEMFS || !memfs_is_dir(entry->inode_index)) {
    return -1;
  }
  return memfs_dir_readdir(entry->inode_index, &entry->offset, out);
}

int proc_chdir(const char *path) {
  int proc_index = proc_index_for_current();
  int inode_index;

  if (proc_index < 0) {
    return -1;
  }
  if (memfs_chdir_at(g_procs[proc_index].cwd_inode, path, &inode_index) != 0) {
    return -1;
  }
  g_procs[proc_index].cwd_inode = inode_index;
  return 0;
}

int proc_getcwd(char *buf, uint32_t cap) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return -1;
  }
  return memfs_format_path(g_procs[proc_index].cwd_inode, buf, cap);
}

void proc_notify_stdin_ready(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].fds[0].type != PROC_FD_STDIN ||
        g_procs[i].wait_target_pid != 0) {
      continue;
    }
    if (sched_task_state(g_procs[i].task_index) == PROC_STATE_BLOCKED) {
      (void)sched_wake_task(g_procs[i].task_index);
    }
  }
}

int proc_try_exit_killed_current(void) {
  int proc_index = proc_index_for_current();

  if (proc_index < 0) {
    return 0;
  }
  if (g_procs[proc_index].kill_pending) {
    proc_exit_current(-1);
  }
  return 0;
}

int proc_pick_task_to_run_locked(void) { return -1; }

int proc_task_state_locked(int task_index) { return sched_task_state(task_index); }

int proc_task_pid_locked(int task_index) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0 || !g_procs[proc_index].used) {
    return -1;
  }
  return g_procs[proc_index].pid;
}

int proc_task_should_run_locked(int task_index) {
  return proc_task_state_locked(task_index) == PROC_STATE_READY;
}

int proc_find_runnable_foreground_locked(void) { return -1; }

void proc_mark_ready_locked(int task_index) { (void)task_index; }

void proc_mark_running_locked(int task_index) { (void)task_index; }

void proc_mark_blocked_locked(int task_index) { (void)task_index; }

void proc_maybe_reap_killed_locked(int task_index) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }
  if (g_procs[proc_index].kill_pending &&
      sched_task_state(task_index) == PROC_STATE_RUNNING) {
    proc_on_task_exit(task_index, -1);
  }
}

int proc_find_zombie_child_locked(int parent_pid, int target_pid,
                                  int *child_task_index) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].ppid != parent_pid) {
      continue;
    }
    if (target_pid != -1 && g_procs[i].pid != target_pid) {
      continue;
    }
    if (sched_task_state(g_procs[i].task_index) == PROC_STATE_ZOMBIE) {
      if (child_task_index != NULL) {
        *child_task_index = g_procs[i].task_index;
      }
      return g_procs[i].pid;
    }
  }
  return -1;
}

int proc_find_waitable_child_locked(int parent_pid, int target_pid) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].ppid != parent_pid) {
      continue;
    }
    if (target_pid != -1 && g_procs[i].pid != target_pid) {
      continue;
    }
    return g_procs[i].pid;
  }
  return -1;
}

int proc_parent_pid_locked(int task_index) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0) {
    return -1;
  }
  return g_procs[proc_index].ppid;
}

int proc_is_shell_pid(int pid) { return pid == 1; }

int proc_task_cwd_locked(int task_index) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0) {
    return 0;
  }
  return g_procs[proc_index].cwd_inode;
}

void proc_set_task_cwd_locked(int task_index, int inode_index) {
  int proc_index = proc_index_for_task(task_index);

  if (proc_index < 0) {
    return;
  }
  g_procs[proc_index].cwd_inode = inode_index;
}

void proc_reset_runtime_state_locked(void) {}

void proc_copy_task_name_locked(int task_index, char *buf, uint32_t cap) {
  int proc_index;
  int i = 0;

  if (buf == NULL || cap == 0U) {
    return;
  }

  proc_index = proc_index_for_task(task_index);
  if (proc_index < 0 || !g_procs[proc_index].used) {
    buf[0] = '\0';
    return;
  }

  while ((uint32_t)i + 1U < cap && g_procs[proc_index].name[i] != '\0') {
    buf[i] = g_procs[proc_index].name[i];
    i++;
  }
  buf[i] = '\0';
}
