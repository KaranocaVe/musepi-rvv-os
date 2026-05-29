#include "os.h"

struct proc_fd {
  int type;
  int inode_index;
  int offset;
  int flags;
};

struct proc_image_ref {
  void *allocation;
  reg_t image_base;
  reg_t entry_pc;
  uint32_t image_size;
  uint32_t memory_size;
  const struct prog_symbol_entry *symtab;
  uint32_t symtab_count;
  char program_name[PROC_NAME_MAX];
  int refs;
};

struct proc_entry {
  int used;
  int pid;
  int ppid;
  int task_index;
  int is_init;
  int exit_status;
  int kill_pending;
  volatile uint32_t *wait_u32_addr;
  uint32_t wait_u32_expected;
  int wait_target_pid;
  int wait_result_pid;
  int wait_result_status;
  int *wait_status_ptr;
  int cwd_inode;
  struct proc_image_ref *image_ref;
  int argc;
  char argv[PROC_ARG_BYTES];
  int argv_offsets[PROC_MAX_ARGS];
  char name[PROC_NAME_MAX];
  struct proc_fd fds[PROC_MAX_FDS];
};

static struct proc_entry g_procs[MAX_TASKS];
static int g_task_to_proc[MAX_TASKS];
static int g_next_pid = 1;
static int g_init_pid = -1;

static uint32_t proc_min_u32(uint32_t lhs, uint32_t rhs) {
  return lhs < rhs ? lhs : rhs;
}

static int proc_open_mode(int flags) {
  return flags & 0x3;
}

static int proc_fd_can_read(int flags) {
  int mode = proc_open_mode(flags);

  return mode == O_RDONLY || mode == O_RDWR;
}

static int proc_fd_can_write(int flags) {
  int mode = proc_open_mode(flags);

  return mode == O_WRONLY || mode == O_RDWR;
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

static void proc_copy_symbol_name(char *dst, const char *src, uint32_t cap) {
  uint32_t i = 0U;

  if (dst == NULL || cap == 0U) {
    return;
  }
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }
  while (src[i] != '\0' && i + 1U < cap) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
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

static int proc_alloc_pid_locked(void) {
  int pid = g_next_pid++;

  if (pid <= 0) {
    g_next_pid = 2;
    pid = 1;
  }
  return pid;
}

static int proc_find_free_index_locked(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used) {
      return i;
    }
  }
  return -1;
}

static int proc_find_index_by_pid_locked(int pid) {
  for (int i = 0; i < MAX_TASKS; i++) {
    if (g_procs[i].used && g_procs[i].pid == pid) {
      return i;
    }
  }
  return -1;
}

static int proc_index_for_task_locked(int task_index) {
  if (task_index < 0 || task_index >= MAX_TASKS) {
    return -1;
  }
  return g_task_to_proc[task_index];
}

static int proc_index_for_current_locked(void) {
  return proc_index_for_task_locked(sched_current_task_index_locked());
}

static int proc_current_entry_locked(void) {
  int proc_index = proc_index_for_current_locked();

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return -1;
  }
  return proc_index;
}

static int proc_effective_init_pid_locked(void) {
  return g_init_pid > 0 ? g_init_pid : 1;
}

static void proc_complete_blocked_syscall_locked(int proc_index, reg_t retval) {
  int task_index;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }

  task_index = g_procs[proc_index].task_index;
  if (task_index < 0 ||
      sched_task_state_locked(task_index) != PROC_STATE_BLOCKED) {
    return;
  }

  g_procs[proc_index].wait_u32_addr = NULL;
  g_procs[proc_index].wait_u32_expected = 0U;
  g_procs[proc_index].wait_target_pid = 0;
  g_procs[proc_index].wait_status_ptr = NULL;
  (void)sched_resume_blocked_syscall_locked(task_index, retval);
}

static void proc_init_stdio(struct proc_entry *proc, uint32_t flags) {
  if (proc == NULL) {
    return;
  }

  proc->fds[0].type =
      (flags & TASK_FLAG_FOREGROUND) != 0U ? PROC_FD_STDIN : PROC_FD_NONE;
  proc->fds[0].flags = O_RDONLY;
  proc->fds[1].type = PROC_FD_STDOUT;
  proc->fds[1].flags = O_WRONLY;
  proc->fds[2].type = PROC_FD_STDERR;
  proc->fds[2].flags = O_WRONLY;
}

static void proc_close_all_fds_locked(struct proc_entry *proc) {
  if (proc == NULL) {
    return;
  }
  for (int fd = 0; fd < PROC_MAX_FDS; fd++) {
    util_zero(&proc->fds[fd], sizeof(proc->fds[fd]));
  }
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
    len = util_str_len(argv[i]) + 1;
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

static void proc_release_image_ref(struct proc_image_ref *image_ref) {
  void *allocation = NULL;

  if (image_ref == NULL) {
    return;
  }

  sched_lock();
  image_ref->refs--;
  if (image_ref->refs == 0) {
    allocation = image_ref->allocation;
  } else {
    image_ref = NULL;
  }
  sched_unlock();

  if (allocation != NULL) {
    kfree(allocation);
  }
  if (image_ref != NULL) {
    kfree(image_ref);
  }
}

static void proc_release_slot_locked(int proc_index, int reap_task_slot) {
  int task_index;
  struct proc_image_ref *image_ref;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }

  task_index = g_procs[proc_index].task_index;
  image_ref = g_procs[proc_index].image_ref;
  proc_close_all_fds_locked(&g_procs[proc_index]);
  util_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  if (task_index >= 0 && task_index < MAX_TASKS) {
    g_task_to_proc[task_index] = -1;
    if (reap_task_slot &&
        sched_task_state_locked(task_index) != PROC_STATE_UNUSED) {
      (void)sched_reap_task_locked(task_index);
    }
  }

  if (image_ref != NULL) {
    sched_unlock();
    proc_release_image_ref(image_ref);
    sched_lock();
  }
}

static int proc_reap_zombie_index_locked(int proc_index, int *status) {
  int pid;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return -1;
  }
  if (sched_task_state_locked(g_procs[proc_index].task_index) !=
      PROC_STATE_ZOMBIE) {
    return -1;
  }

  pid = g_procs[proc_index].pid;
  if (status != NULL) {
    *status = g_procs[proc_index].exit_status;
  }
  proc_release_slot_locked(proc_index, 1);
  return pid;
}

static int proc_parent_cwd_locked(int parent_pid) {
  int parent_index;

  if (parent_pid <= 0) {
    return 0;
  }
  parent_index = proc_find_index_by_pid_locked(parent_pid);
  if (parent_index < 0 || !g_procs[parent_index].used) {
    return 0;
  }
  return g_procs[parent_index].cwd_inode;
}

static void proc_notify_waiter_on_exit_locked(int child_pid, int parent_pid,
                                              int exit_status) {
  int parent_index = proc_find_index_by_pid_locked(parent_pid);
  int child_index = proc_find_index_by_pid_locked(child_pid);

  if (parent_index < 0 || !g_procs[parent_index].used) {
    return;
  }

  if (g_procs[parent_index].wait_target_pid != -1 &&
      g_procs[parent_index].wait_target_pid != child_pid) {
    return;
  }

  g_procs[parent_index].wait_target_pid = 0;
  g_procs[parent_index].wait_result_pid = child_pid;
  g_procs[parent_index].wait_result_status = exit_status;
  if (g_procs[parent_index].wait_status_ptr != NULL) {
    *g_procs[parent_index].wait_status_ptr = exit_status;
  }
  if (sched_task_state_locked(g_procs[parent_index].task_index) ==
          PROC_STATE_BLOCKED &&
      child_index >= 0 && g_procs[child_index].used &&
      sched_task_state_locked(g_procs[child_index].task_index) ==
          PROC_STATE_ZOMBIE) {
    (void)proc_reap_zombie_index_locked(child_index, NULL);
    proc_complete_blocked_syscall_locked(parent_index, (reg_t)child_pid);
  }
}

static void proc_reparent_children_locked(int from_pid, int to_pid) {
  if (to_pid <= 0) {
    return;
  }

  for (int i = 0; i < MAX_TASKS; i++) {
    if (g_procs[i].used && g_procs[i].ppid == from_pid) {
      g_procs[i].ppid = to_pid;
    }
  }
}

static int proc_bind_slot_locked(int task_index, const char *name,
                                 uint32_t flags, int is_init, int parent_pid,
                                 int argc, const char *const argv[],
                                 int cwd_inode,
                                 struct proc_image_ref *image_ref) {
  int proc_index = proc_find_free_index_locked();
  int pid;

  if (proc_index < 0 || task_index < 0 || task_index >= MAX_TASKS) {
    return -1;
  }

  util_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
  pid = is_init ? 1 : proc_alloc_pid_locked();
  g_procs[proc_index].used = 1;
  g_procs[proc_index].pid = pid;
  g_procs[proc_index].ppid =
      is_init
          ? 0
          : (parent_pid > 0 ? parent_pid : proc_effective_init_pid_locked());
  g_procs[proc_index].task_index = task_index;
  g_procs[proc_index].is_init = is_init;
  g_procs[proc_index].wait_target_pid = 0;
  g_procs[proc_index].cwd_inode = cwd_inode;
  g_procs[proc_index].image_ref = image_ref;
  proc_copy_name(g_procs[proc_index].name, name);
  proc_init_stdio(&g_procs[proc_index], flags);
  if (proc_copy_argv(&g_procs[proc_index], argc, argv) != 0) {
    util_zero(&g_procs[proc_index], sizeof(g_procs[proc_index]));
    return -1;
  }
  g_task_to_proc[task_index] = proc_index;

  if (is_init) {
    g_init_pid = pid;
    if (g_next_pid <= pid) {
      g_next_pid = pid + 1;
    }
  }
  return pid;
}

static int proc_spawn_task_locked(int task_index, const char *name,
                                  uint32_t flags, int is_init, int parent_pid,
                                  int argc, const char *const argv[],
                                  int cwd_inode,
                                  struct proc_image_ref *image_ref) {
  int pid;
  int proc_index;

  pid = proc_bind_slot_locked(task_index, name, flags, is_init, parent_pid,
                              argc, argv, cwd_inode, image_ref);
  if (pid < 0) {
    return -1;
  }

  if (sched_set_task_state_locked(task_index, PROC_STATE_READY) != 0) {
    proc_index = proc_index_for_task_locked(task_index);
    if (proc_index >= 0) {
      proc_release_slot_locked(proc_index, 1);
    }
    return -1;
  }
  return pid;
}

static void proc_finish_exit_locked(int proc_index, int exit_status) {
  int task_index;
  int exiting_pid;
  int parent_pid;

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }

  task_index = g_procs[proc_index].task_index;
  exiting_pid = g_procs[proc_index].pid;
  parent_pid = g_procs[proc_index].ppid;
  g_procs[proc_index].exit_status = exit_status;
  g_procs[proc_index].kill_pending = 0;
  g_procs[proc_index].wait_u32_addr = NULL;
  g_procs[proc_index].wait_u32_expected = 0U;
  proc_close_all_fds_locked(&g_procs[proc_index]);
  (void)sched_set_task_state_locked(task_index, PROC_STATE_ZOMBIE);
  proc_reparent_children_locked(exiting_pid, g_init_pid);
  proc_notify_waiter_on_exit_locked(exiting_pid, parent_pid, exit_status);
}

static void proc_on_task_exit_locked(int task_index, int exit_status) {
  int proc_index = proc_index_for_task_locked(task_index);

  if (task_index < 0 || task_index >= MAX_TASKS) {
    return;
  }
  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    (void)sched_reap_task_locked(task_index);
    return;
  }
  if (sched_task_state_locked(task_index) == PROC_STATE_ZOMBIE) {
    return;
  }

  proc_finish_exit_locked(proc_index, exit_status);
}

static int proc_load_image(const char *path, int cwd_inode,
                           struct prog_image_header *out_header,
                           struct proc_image_ref **out_image_ref) {
  struct prog_image_header header;
  char header_buf[sizeof(header)];
  char *image_allocation = NULL;
  struct proc_image_ref *image_ref = NULL;
  struct stat st;
  int inode_index;
  int offset = 0;
  int file_size;

  if (path == NULL || out_header == NULL || out_image_ref == NULL) {
    return -1;
  }

  if (memfs_stat_at(cwd_inode, path, &st) != 0 || st.type != MEMFS_TYPE_FILE ||
      st.size < 0) {
    return -1;
  }
  inode_index = memfs_lookup_at(cwd_inode, path);
  if (inode_index < 0 || memfs_is_dir(inode_index)) {
    return -1;
  }

  file_size = memfs_file_read(inode_index, &offset, header_buf, sizeof(header));
  if (file_size != (int)sizeof(header)) {
    return -1;
  }
  for (size_t i = 0; i < sizeof(header); i++) {
    ((uint8_t *)&header)[i] = (uint8_t)header_buf[i];
  }
  file_size = st.size;
  if (proc_validate_program_image(&header, (uint32_t)file_size) != 0) {
    return -1;
  }

  image_allocation = kmalloc((size_t)header.memory_size);
  if (image_allocation == NULL) {
    return -1;
  }
  util_zero(image_allocation, (size_t)header.memory_size);

  {
    uint32_t total = 0U;

    offset = (int)sizeof(header);
    while (total < header.image_size) {
      int n = memfs_file_read(inode_index, &offset, &image_allocation[total],
                              proc_min_u32(128U, header.image_size - total));

      if (n <= 0) {
        kfree(image_allocation);
        return -1;
      }
      total += (uint32_t)n;
    }
  }

  image_ref = (struct proc_image_ref *)kmalloc(sizeof(*image_ref));
  if (image_ref == NULL) {
    kfree(image_allocation);
    return -1;
  }
  image_ref->allocation = image_allocation;
  image_ref->image_base = (reg_t)image_allocation;
  image_ref->entry_pc = (reg_t)(image_allocation + header.entry_offset);
  image_ref->image_size = header.image_size;
  image_ref->memory_size = header.memory_size;
  image_ref->refs = 1;

  *out_header = header;
  *out_image_ref = image_ref;
  return 0;
}

static int proc_attach_symtab(struct proc_image_ref *image_ref,
                              const uint8_t *symtab, uint32_t symtab_size,
                              const char *program_name) {
  if (image_ref == NULL) {
    return -1;
  }

  image_ref->symtab = NULL;
  image_ref->symtab_count = 0U;
  proc_copy_name(image_ref->program_name, program_name);
  if (symtab == NULL || symtab_size == 0U) {
    return 0;
  }
  if ((symtab_size % sizeof(struct prog_symbol_entry)) != 0U) {
    return -1;
  }

  image_ref->symtab = (const struct prog_symbol_entry *)symtab;
  image_ref->symtab_count =
      symtab_size / (uint32_t)sizeof(struct prog_symbol_entry);
  return 0;
}

static int proc_alloc_fd_locked(struct proc_entry *proc) {
  for (int fd = 3; fd < PROC_MAX_FDS; fd++) {
    if (proc->fds[fd].type == PROC_FD_NONE) {
      return fd;
    }
  }
  return -1;
}

static int proc_reserve_fd_locked(struct proc_entry *proc) {
  int fd = proc_alloc_fd_locked(proc);

  if (fd >= 0) {
    proc->fds[fd].type = PROC_FD_RESERVED;
  }
  return fd;
}

static void proc_release_fd_reservation_locked(struct proc_entry *proc,
                                               int fd) {
  if (proc == NULL || fd < 3 || fd >= PROC_MAX_FDS ||
      proc->fds[fd].type != PROC_FD_RESERVED) {
    return;
  }
  util_zero(&proc->fds[fd], sizeof(proc->fds[fd]));
}

static int proc_open_memfs_target(int cwd_inode, const char *path, int flags) {
  int inode_index;

  inode_index = memfs_lookup_at(cwd_inode, path);
  if (inode_index < 0) {
    if ((flags & O_CREATE) == 0) {
      return -1;
    }
    inode_index = memfs_create_file_at(cwd_inode, path);
  }
  if (inode_index < 0) {
    return -1;
  }
  if ((flags & O_TRUNC) != 0) {
    if (memfs_is_dir(inode_index) != 0) {
      return -1;
    }
    if (memfs_truncate_inode(inode_index) != 0) {
      return -1;
    }
  }
  return inode_index;
}

void proc_init(void) {
  for (int i = 0; i < MAX_TASKS; i++) {
    util_zero(&g_procs[i], sizeof(g_procs[i]));
    g_task_to_proc[i] = -1;
  }
  g_next_pid = 1;
  g_init_pid = -1;
}

void proc_init_hart(void) {}

int proc_spawn_init_task(task_entry_t entry, const char *name,
                         uint32_t priority, uint32_t flags, int argc,
                         const char *const argv[]) {
  int task_index;
  int pid;

  task_index = task_create_slot_with_flags_suspended(
      entry, priority, flags | TASK_FLAG_FOREGROUND);
  if (task_index < 0) {
    return -1;
  }

  sched_lock();
  pid = proc_spawn_task_locked(task_index, name, flags | TASK_FLAG_FOREGROUND,
                               1, 0, argc, argv, 0, NULL);
  sched_unlock();
  return pid;
}

int proc_spawn(task_entry_t entry, const char *name, uint32_t priority,
               uint32_t flags, int parent_pid, int argc,
               const char *const argv[]) {
  int task_index;
  int pid;
  int cwd_inode;

  task_index = task_create_slot_with_flags_suspended(entry, priority, flags);
  if (task_index < 0) {
    return -1;
  }

  sched_lock();
  cwd_inode = proc_parent_cwd_locked(parent_pid);
  pid = proc_spawn_task_locked(task_index, name, flags, 0, parent_pid, argc,
                               argv, cwd_inode, NULL);
  sched_unlock();
  return pid;
}

int proc_spawn_init_image(const char *path, const char *name, uint32_t priority,
                          uint32_t flags, int argc, const char *const argv[]) {
  struct prog_image_header header;
  struct proc_image_ref *image_ref = NULL;
  const uint8_t *symtab = NULL;
  const char *program_name = name;
  uint32_t symtab_size = 0U;
  uint32_t spawn_flags;
  int task_index;
  int pid;

  if (path == NULL || name == NULL) {
    return -1;
  }
  if (proc_load_image(path, 0, &header, &image_ref) != 0) {
    return -1;
  }
  (void)user_program_lookup_symtab(path, &symtab, &symtab_size, &program_name);
  if (proc_attach_symtab(image_ref, symtab, symtab_size, program_name) != 0) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  spawn_flags = (flags | TASK_FLAG_FOREGROUND) |
                (uint32_t)proc_program_flags_from_image_flags(header.flags);
  sched_note_user_code_loaded();
  task_index = task_create_slot_from_pc_suspended(image_ref->entry_pc, priority,
                                                  spawn_flags);
  if (task_index < 0) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  sched_lock();
  pid = proc_spawn_task_locked(task_index, name, spawn_flags, 1, 0, argc, argv,
                               0, image_ref);
  sched_unlock();
  if (pid < 0) {
    proc_release_image_ref(image_ref);
  }
  return pid;
}

int proc_spawn_image(const char *path, const char *name, uint32_t priority,
                     uint32_t flags, int parent_pid, int argc,
                     const char *const argv[], const uint8_t *symtab,
                     uint32_t symtab_size) {
  struct prog_image_header header;
  struct proc_image_ref *image_ref = NULL;
  uint32_t spawn_flags;
  int cwd_inode = 0;
  int task_index;
  int pid;

  if (path == NULL || name == NULL) {
    return -1;
  }

  sched_lock();
  if (parent_pid > 0) {
    cwd_inode = proc_parent_cwd_locked(parent_pid);
  } else {
    int proc_index = proc_index_for_current_locked();

    if (proc_index >= 0 && g_procs[proc_index].used) {
      cwd_inode = g_procs[proc_index].cwd_inode;
    }
  }
  sched_unlock();

  if (proc_load_image(path, cwd_inode, &header, &image_ref) != 0) {
    return -1;
  }
  if (proc_attach_symtab(image_ref, symtab, symtab_size, name) != 0) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  spawn_flags =
      flags | (uint32_t)proc_program_flags_from_image_flags(header.flags);
  sched_note_user_code_loaded();
  task_index = task_create_slot_from_pc_suspended(image_ref->entry_pc, priority,
                                                  spawn_flags);
  if (task_index < 0) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  sched_lock();
  pid = proc_spawn_task_locked(task_index, name, spawn_flags, 0, parent_pid,
                               argc, argv, cwd_inode, image_ref);
  sched_unlock();
  if (pid < 0) {
    proc_release_image_ref(image_ref);
  }
  return pid;
}

int proc_spawn_shared_current_image_offset(long entry_offset, const char *name,
                                           uint32_t priority, uint32_t flags,
                                           int parent_pid, int argc,
                                           const char *const argv[]) {
  int parent_index;
  int cwd_inode;
  int task_index;
  int pid;
  struct proc_image_ref *image_ref;
  long shared_entry_pc;
  long image_base;
  long image_limit;

  sched_lock();
  parent_index = proc_current_entry_locked();
  if (parent_index < 0 || g_procs[parent_index].image_ref == NULL) {
    sched_unlock();
    return -1;
  }

  image_ref = g_procs[parent_index].image_ref;
  image_ref->refs++;
  cwd_inode = g_procs[parent_index].cwd_inode;
  image_base = (long)image_ref->image_base;
  image_limit = image_base + (long)image_ref->image_size;
  shared_entry_pc = (long)image_ref->entry_pc + entry_offset;
  sched_unlock();

  if (shared_entry_pc < image_base || shared_entry_pc >= image_limit) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  asm volatile("fence.i" ::: "memory");
  task_index = task_create_slot_from_pc_suspended((reg_t)shared_entry_pc,
                                                  priority, flags);
  if (task_index < 0) {
    proc_release_image_ref(image_ref);
    return -1;
  }

  sched_lock();
  pid =
      proc_spawn_task_locked(task_index, name != NULL ? name : "worker", flags,
                             0, parent_pid, argc, argv, cwd_inode, image_ref);
  sched_unlock();
  if (pid < 0) {
    proc_release_image_ref(image_ref);
  }
  return pid;
}

int proc_find_symbol_for_pc(reg_t pc, char *name, uint32_t cap,
                            reg_t *symbol_pc, uint32_t *symbol_size,
                            int *pid_out, const char **prog_out) {
  int found = -1;

  sched_lock();
  for (int i = 0; i < MAX_TASKS; i++) {
    struct proc_image_ref *image_ref;

    if (!g_procs[i].used || g_procs[i].image_ref == NULL) {
      continue;
    }
    image_ref = g_procs[i].image_ref;
    if (pc < image_ref->image_base) {
      continue;
    }
    if (image_ref->symtab != NULL && image_ref->symtab_count != 0U) {
      reg_t rel = pc - image_ref->image_base;

      for (uint32_t j = 0; j < image_ref->symtab_count; j++) {
        reg_t start = (reg_t)image_ref->symtab[j].value;
        reg_t end = start + (reg_t)image_ref->symtab[j].size;

        if (rel < start || rel >= end) {
          continue;
        }
        if (name != NULL && cap != 0U) {
          proc_copy_symbol_name(name, image_ref->symtab[j].name, cap);
        }
        if (symbol_pc != NULL) {
          *symbol_pc = image_ref->image_base + start;
        }
        if (symbol_size != NULL) {
          *symbol_size = image_ref->symtab[j].size;
        }
        if (pid_out != NULL) {
          *pid_out = g_procs[i].pid;
        }
        if (prog_out != NULL) {
          *prog_out = image_ref->program_name;
        }
        found = 0;
        goto out;
      }
    }
  }
out:
  sched_unlock();
  return found;
}

int proc_pid_for_task_locked(int task_index) {
  int proc_index = proc_index_for_task_locked(task_index);

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return -1;
  }
  return g_procs[proc_index].pid;
}

int proc_prepare_schedule(int hart, int previous_task_index) {
  (void)hart;
  proc_maybe_reap_killed_locked(previous_task_index);
  return 0;
}

void proc_on_task_exit(int task_index, int exit_status) {
  sched_lock();
  proc_on_task_exit_locked(task_index, exit_status);
  sched_unlock();
}

int proc_current_pid(void) {
  int pid = 1;

  sched_lock();
  {
    int proc_index = proc_current_entry_locked();

    if (proc_index >= 0) {
      pid = g_procs[proc_index].pid;
    }
  }
  sched_unlock();
  return pid;
}

int proc_current_ppid(void) {
  int ppid = 0;

  sched_lock();
  {
    int proc_index = proc_current_entry_locked();

    if (proc_index >= 0) {
      ppid = g_procs[proc_index].ppid;
    }
  }
  sched_unlock();
  return ppid;
}

int proc_current_task_index(void) {
  return sched_current_task_index();
}

int proc_current_is_foreground(void) {
  int is_foreground = 0;

  sched_lock();
  {
    int proc_index = proc_current_entry_locked();

    if (proc_index >= 0) {
      is_foreground = g_procs[proc_index].fds[0].type == PROC_FD_STDIN;
    }
  }
  sched_unlock();
  return is_foreground;
}

int proc_current_argc(void) {
  int argc = -1;

  sched_lock();
  {
    int proc_index = proc_current_entry_locked();

    if (proc_index >= 0) {
      argc = g_procs[proc_index].argc;
    }
  }
  sched_unlock();
  return argc;
}

int proc_current_getarg(int index, char *buf, uint32_t cap) {
  int proc_index;
  int arg_offset;
  int i = 0;

  if (buf == NULL || cap == 0U) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || index < 0 || index >= g_procs[proc_index].argc) {
    sched_unlock();
    return -1;
  }

  arg_offset = g_procs[proc_index].argv_offsets[index];
  if (arg_offset < 0 || arg_offset >= PROC_ARG_BYTES) {
    sched_unlock();
    return -1;
  }
  while ((uint32_t)i + 1U < cap &&
         g_procs[proc_index].argv[arg_offset + i] != '\0') {
    buf[i] = g_procs[proc_index].argv[arg_offset + i];
    i++;
  }
  buf[i] = '\0';
  sched_unlock();
  return 0;
}

int proc_waitpid(int pid, int *status) {
  int self_index;
  int self_pid;

  if (pid == 0 || pid < -1) {
    return -1;
  }

  sched_lock();
  self_index = proc_current_entry_locked();
  if (self_index < 0) {
    sched_unlock();
    return -1;
  }
  self_pid = g_procs[self_index].pid;

  g_procs[self_index].wait_result_pid = 0;
  g_procs[self_index].wait_result_status = 0;

  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].ppid != self_pid) {
      continue;
    }
    if (pid != -1 && g_procs[i].pid != pid) {
      continue;
    }
    if (sched_task_state_locked(g_procs[i].task_index) == PROC_STATE_ZOMBIE) {
      int rc = proc_reap_zombie_index_locked(i, status);

      g_procs[self_index].wait_target_pid = 0;
      g_procs[self_index].wait_status_ptr = NULL;
      sched_unlock();
      return rc;
    }
    g_procs[self_index].wait_target_pid = pid;
    g_procs[self_index].wait_status_ptr = status;
    if (sched_set_task_state_locked(g_procs[self_index].task_index,
                                    PROC_STATE_BLOCKED) != 0) {
      g_procs[self_index].wait_target_pid = 0;
      g_procs[self_index].wait_status_ptr = NULL;
      sched_unlock();
      return -1;
    }
    sched_unlock();
    prof_note_sched_reason(4U);
    schedule();
    panic("proc_waitpid resumed unexpectedly");
  }

  g_procs[self_index].wait_target_pid = 0;
  g_procs[self_index].wait_status_ptr = NULL;
  sched_unlock();
  return -1;
}

int proc_kill(int pid) {
  int proc_index;
  int task_index;
  int state;

  sched_lock();
  proc_index = proc_find_index_by_pid_locked(pid);
  if (pid <= 0 || pid == g_init_pid || proc_index < 0 ||
      !g_procs[proc_index].used) {
    sched_unlock();
    return -1;
  }

  task_index = g_procs[proc_index].task_index;
  state = sched_task_state_locked(task_index);
  if (state == PROC_STATE_ZOMBIE || state == PROC_STATE_UNUSED) {
    sched_unlock();
    return 0;
  }

  g_procs[proc_index].kill_pending = 1;
  if (state == PROC_STATE_READY || state == PROC_STATE_BLOCKED) {
    proc_finish_exit_locked(proc_index, -1);
  }
  sched_unlock();
  return 0;
}

void proc_exit_current(int status) {
  int task_index = proc_current_task_index();

  if (task_index < 0) {
    panic("proc_exit_current without current task");
  }

  proc_on_task_exit(task_index, status);
  prof_note_sched_reason(5U);
  schedule();
  panic("proc_exit_current resumed unexpectedly");
}

int proc_list(struct proc_info *buf, int max_count) {
  int count = 0;

  if (buf == NULL || max_count <= 0) {
    return -1;
  }

  sched_lock();
  for (int i = 0; i < MAX_TASKS && count < max_count; i++) {
    if (!g_procs[i].used) {
      continue;
    }
    buf[count].pid = g_procs[i].pid;
    buf[count].ppid = g_procs[i].ppid;
    buf[count].state = sched_task_state_locked(g_procs[i].task_index);
    buf[count].priority = sched_task_priority_locked(g_procs[i].task_index);
    buf[count].flags = sched_task_flags_locked(g_procs[i].task_index);
    buf[count].exit_status = g_procs[i].exit_status;
    proc_copy_name(buf[count].name, g_procs[i].name);
    count++;
  }
  sched_unlock();
  return count;
}

int proc_wait_u32(volatile uint32_t *addr, uint32_t expected) {
  int proc_index;
  int task_index;

  if (addr == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0) {
    sched_unlock();
    return -1;
  }
  if (*addr != expected) {
    sched_unlock();
    return 0;
  }

  task_index = g_procs[proc_index].task_index;
  g_procs[proc_index].wait_u32_addr = addr;
  g_procs[proc_index].wait_u32_expected = expected;
  if (sched_set_task_state_locked(task_index, PROC_STATE_BLOCKED) != 0) {
    g_procs[proc_index].wait_u32_addr = NULL;
    g_procs[proc_index].wait_u32_expected = 0U;
    sched_unlock();
    return -1;
  }
  sched_unlock();
  prof_note_sched_reason(4U);
  schedule();
  panic("proc_wait_u32 resumed unexpectedly");
  return -1;
}

int proc_wake_u32(volatile uint32_t *addr, int max_count) {
  int woke = 0;

  if (addr == NULL || max_count == 0) {
    return 0;
  }
  if (max_count < 0) {
    max_count = MAX_TASKS;
  }

  sched_lock();
  for (int i = 0; i < MAX_TASKS && woke < max_count; i++) {
    int task_index;

    if (!g_procs[i].used || g_procs[i].wait_u32_addr != addr) {
      continue;
    }
    task_index = g_procs[i].task_index;
    if (sched_task_state_locked(task_index) != PROC_STATE_BLOCKED) {
      g_procs[i].wait_u32_addr = NULL;
      g_procs[i].wait_u32_expected = 0U;
      continue;
    }
    if (*addr == g_procs[i].wait_u32_expected) {
      continue;
    }
    proc_complete_blocked_syscall_locked(i, 0U);
    woke++;
  }
  sched_unlock();
  return woke;
}

int proc_fd_read(int fd, char *buf, uint32_t count) {
  int proc_index;
  struct proc_fd snapshot;
  int result;
  int new_offset;

  if (buf == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    sched_unlock();
    return -1;
  }
  snapshot = g_procs[proc_index].fds[fd];
  if (snapshot.type == PROC_FD_NONE || snapshot.type == PROC_FD_RESERVED ||
      !proc_fd_can_read(snapshot.flags)) {
    sched_unlock();
    return -1;
  }
  sched_unlock();

  switch (snapshot.type) {
  case PROC_FD_STDIN:
    return uart_read(buf, count);
  case PROC_FD_MEMFS:
    if (memfs_is_dir(snapshot.inode_index)) {
      return -1;
    }
    new_offset = snapshot.offset;
    result = memfs_file_read(snapshot.inode_index, &new_offset, buf, count);
    if (result > 0) {
      sched_lock();
      proc_index = proc_current_entry_locked();
      if (proc_index >= 0 &&
          g_procs[proc_index].fds[fd].type == PROC_FD_MEMFS &&
          g_procs[proc_index].fds[fd].inode_index == snapshot.inode_index &&
          g_procs[proc_index].fds[fd].offset == snapshot.offset) {
        g_procs[proc_index].fds[fd].offset = new_offset;
      }
      sched_unlock();
    }
    return result;
  default:
    return -1;
  }
}

int proc_fd_write(int fd, const char *buf, uint32_t count) {
  int proc_index;
  struct proc_fd snapshot;
  int result;
  int new_offset;

  if (buf == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    sched_unlock();
    return -1;
  }
  snapshot = g_procs[proc_index].fds[fd];
  if (snapshot.type == PROC_FD_NONE || snapshot.type == PROC_FD_RESERVED ||
      !proc_fd_can_write(snapshot.flags)) {
    sched_unlock();
    return -1;
  }
  sched_unlock();

  switch (snapshot.type) {
  case PROC_FD_STDOUT:
  case PROC_FD_STDERR: {
    return console_write(buf, count);
  }
  case PROC_FD_MEMFS:
    if (memfs_is_dir(snapshot.inode_index)) {
      return -1;
    }
    new_offset = snapshot.offset;
    result = memfs_file_write(snapshot.inode_index, &new_offset, buf, count, 0);
    if (result > 0) {
      sched_lock();
      proc_index = proc_current_entry_locked();
      if (proc_index >= 0 &&
          g_procs[proc_index].fds[fd].type == PROC_FD_MEMFS &&
          g_procs[proc_index].fds[fd].inode_index == snapshot.inode_index &&
          g_procs[proc_index].fds[fd].offset == snapshot.offset) {
        g_procs[proc_index].fds[fd].offset = new_offset;
      }
      sched_unlock();
    }
    return result;
  default:
    return -1;
  }
}

int proc_fd_open(const char *path, int flags) {
  int proc_index;
  int cwd_inode;
  int fd;
  int inode_index;

  if (path == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0) {
    sched_unlock();
    return -1;
  }
  fd = proc_reserve_fd_locked(&g_procs[proc_index]);
  if (fd < 0) {
    sched_unlock();
    return -1;
  }
  cwd_inode = g_procs[proc_index].cwd_inode;
  sched_unlock();

  inode_index = proc_open_memfs_target(cwd_inode, path, flags);
  if (inode_index < 0) {
    sched_lock();
    proc_index = proc_current_entry_locked();
    if (proc_index >= 0) {
      proc_release_fd_reservation_locked(&g_procs[proc_index], fd);
    }
    sched_unlock();
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || g_procs[proc_index].fds[fd].type != PROC_FD_RESERVED) {
    sched_unlock();
    return -1;
  }
  g_procs[proc_index].fds[fd].type = PROC_FD_MEMFS;
  g_procs[proc_index].fds[fd].inode_index = inode_index;
  g_procs[proc_index].fds[fd].offset = 0;
  g_procs[proc_index].fds[fd].flags = flags;
  sched_unlock();
  return fd;
}

int proc_fd_close(int fd) {
  int proc_index;

  if (fd < 3 || fd >= PROC_MAX_FDS) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || g_procs[proc_index].fds[fd].type == PROC_FD_NONE ||
      g_procs[proc_index].fds[fd].type == PROC_FD_RESERVED) {
    sched_unlock();
    return -1;
  }
  util_zero(&g_procs[proc_index].fds[fd], sizeof(g_procs[proc_index].fds[fd]));
  sched_unlock();
  return 0;
}

int proc_fd_lseek(int fd, int offset, int whence) {
  int proc_index;
  struct proc_fd snapshot;
  struct stat st;
  int base;
  int new_offset;

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    sched_unlock();
    return -1;
  }
  snapshot = g_procs[proc_index].fds[fd];
  sched_unlock();

  if (snapshot.type != PROC_FD_MEMFS || memfs_is_dir(snapshot.inode_index) ||
      memfs_stat_inode(snapshot.inode_index, &st) != 0) {
    return -1;
  }

  switch (whence) {
  case SEEK_SET:
    base = 0;
    break;
  case SEEK_CUR:
    base = snapshot.offset;
    break;
  case SEEK_END:
    base = st.size;
    break;
  default:
    return -1;
  }

  new_offset = base + offset;
  if (new_offset < 0) {
    new_offset = 0;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index >= 0 && g_procs[proc_index].fds[fd].type == PROC_FD_MEMFS &&
      g_procs[proc_index].fds[fd].inode_index == snapshot.inode_index) {
    g_procs[proc_index].fds[fd].offset = new_offset;
  }
  sched_unlock();
  return new_offset;
}

int proc_fd_readdir(int fd, struct dirent *out) {
  int proc_index;
  struct proc_fd snapshot;
  int result;
  int new_offset;

  if (out == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0 || fd < 0 || fd >= PROC_MAX_FDS) {
    sched_unlock();
    return -1;
  }
  snapshot = g_procs[proc_index].fds[fd];
  if (snapshot.type != PROC_FD_MEMFS || snapshot.type == PROC_FD_RESERVED ||
      !proc_fd_can_read(snapshot.flags)) {
    sched_unlock();
    return -1;
  }
  sched_unlock();

  if (!memfs_is_dir(snapshot.inode_index)) {
    return -1;
  }

  new_offset = snapshot.offset;
  result = memfs_dir_readdir(snapshot.inode_index, &new_offset, out);
  if (result > 0) {
    sched_lock();
    proc_index = proc_current_entry_locked();
    if (proc_index >= 0 && g_procs[proc_index].fds[fd].type == PROC_FD_MEMFS &&
        g_procs[proc_index].fds[fd].inode_index == snapshot.inode_index &&
        g_procs[proc_index].fds[fd].offset == snapshot.offset) {
      g_procs[proc_index].fds[fd].offset = new_offset;
    }
    sched_unlock();
  }
  return result;
}

int proc_chdir(const char *path) {
  int proc_index;
  int cwd_inode;
  int inode_index;

  if (path == NULL) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0) {
    sched_unlock();
    return -1;
  }
  cwd_inode = g_procs[proc_index].cwd_inode;
  sched_unlock();

  if (memfs_chdir_at(cwd_inode, path, &inode_index) != 0) {
    return -1;
  }

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index >= 0) {
    g_procs[proc_index].cwd_inode = inode_index;
  }
  sched_unlock();
  return 0;
}

int proc_getcwd(char *buf, uint32_t cap) {
  int proc_index;
  int cwd_inode;

  sched_lock();
  proc_index = proc_current_entry_locked();
  if (proc_index < 0) {
    sched_unlock();
    return -1;
  }
  cwd_inode = g_procs[proc_index].cwd_inode;
  sched_unlock();
  return memfs_format_path(cwd_inode, buf, cap);
}

void proc_notify_stdin_ready(void) {
  sched_lock();
  for (int i = 0; i < MAX_TASKS; i++) {
    if (!g_procs[i].used || g_procs[i].fds[0].type != PROC_FD_STDIN) {
      continue;
    }
    if (sched_task_state_locked(g_procs[i].task_index) == PROC_STATE_BLOCKED &&
        g_procs[i].wait_target_pid == 0) {
      (void)sched_wake_task_locked(g_procs[i].task_index);
    }
  }
  sched_unlock();
}

int proc_try_exit_killed_current(void) {
  int should_exit = 0;

  sched_lock();
  {
    int proc_index = proc_current_entry_locked();

    if (proc_index >= 0 && g_procs[proc_index].kill_pending) {
      should_exit = 1;
    }
  }
  sched_unlock();
  if (should_exit) {
    proc_exit_current(-1);
  }
  return 0;
}

void proc_maybe_reap_killed_locked(int task_index) {
  int proc_index = proc_index_for_task_locked(task_index);

  if (proc_index < 0 || proc_index >= MAX_TASKS || !g_procs[proc_index].used) {
    return;
  }
  if (!g_procs[proc_index].kill_pending) {
    return;
  }
  if (sched_task_state_locked(task_index) == PROC_STATE_RUNNING &&
      !sched_task_active_on_any_hart_locked(task_index)) {
    proc_finish_exit_locked(proc_index, -1);
  }
}

int proc_task_cwd_locked(int task_index) {
  int proc_index = proc_index_for_task_locked(task_index);

  if (proc_index < 0 || !g_procs[proc_index].used) {
    return 0;
  }
  return g_procs[proc_index].cwd_inode;
}
