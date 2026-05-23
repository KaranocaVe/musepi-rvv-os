#include "os.h"

#define USER_PROG_DEFAULT_PRIORITY 8U
#define USER_PROG_HIGH_PRIORITY 4U

extern int user_spawn_builtin_program(const char *prog, int argc,
                                      const char *const argv[]);

struct user_program_spec {
  const char *name;
  const char *path;
  const uint8_t *image;
  uint32_t flags;
  uint32_t priority;
};

static int str_eq_local(const char *lhs, const char *rhs) {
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

extern const uint8_t g_userprog_echo_image[];
extern const uint8_t g_userprog_echo_image_end[];
extern const uint8_t g_userprog_spin_image[];
extern const uint8_t g_userprog_spin_image_end[];
extern const uint8_t g_userprog_cat_image[];
extern const uint8_t g_userprog_cat_image_end[];
extern const uint8_t g_userprog_writefile_image[];
extern const uint8_t g_userprog_writefile_image_end[];
extern const uint8_t g_userprog_bench_image[];
extern const uint8_t g_userprog_bench_image_end[];

static uint32_t embed_range_size(const uint8_t *start, const uint8_t *end) {
  return (uint32_t)(end - start);
}

static const struct user_program_spec g_user_programs[] = {
    {"echo", "/bin/echo", g_userprog_echo_image, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"spin", "/bin/spin", g_userprog_spin_image, 0U, USER_PROG_HIGH_PRIORITY},
    {"cat", "/bin/cat", g_userprog_cat_image, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"writefile", "/bin/writefile", g_userprog_writefile_image, 0U,
     USER_PROG_DEFAULT_PRIORITY},
    {"bench", "/bin/bench", g_userprog_bench_image, 0U,
     USER_PROG_DEFAULT_PRIORITY},
    {"hpc", "/bin/hpc", NULL, TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"schedcmp", "/bin/schedcmp", NULL, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"_hpcw0", "/.sys/_hpcw0", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw1", "/.sys/_hpcw1", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw2", "/.sys/_hpcw2", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw3", "/.sys/_hpcw3", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw4", "/.sys/_hpcw4", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw5", "/.sys/_hpcw5", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw6", "/.sys/_hpcw6", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_hpcw7", "/.sys/_hpcw7", NULL,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, USER_PROG_HIGH_PRIORITY},
    {"_cmprvva", "/.sys/_cmprvva", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvb", "/.sys/_cmprvvb", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvc", "/.sys/_cmprvvc", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvd", "/.sys/_cmprvvd", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvve", "/.sys/_cmprvve", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvf", "/.sys/_cmprvvf", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvg", "/.sys/_cmprvvg", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvh", "/.sys/_cmprvvh", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmprvvi", "/.sys/_cmprvvi", NULL, TASK_FLAG_VECTOR,
     USER_PROG_DEFAULT_PRIORITY},
    {"_cmpl1", "/.sys/_cmpl1", NULL, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"_cmpl2", "/.sys/_cmpl2", NULL, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"_cmpl4", "/.sys/_cmpl4", NULL, 0U, USER_PROG_DEFAULT_PRIORITY},
};

static const struct user_program_spec *find_user_program_by_name(
    const char *name) {
  for (size_t i = 0; i < sizeof(g_user_programs) / sizeof(g_user_programs[0]);
       i++) {
    if (str_eq_local(name, g_user_programs[i].name)) {
      return &g_user_programs[i];
    }
  }
  return NULL;
}

static const struct user_program_spec *find_user_program_by_path(
    const char *path) {
  for (size_t i = 0; i < sizeof(g_user_programs) / sizeof(g_user_programs[0]);
       i++) {
    if (str_eq_local(path, g_user_programs[i].path)) {
      return &g_user_programs[i];
    }
  }
  return NULL;
}

static int ensure_program_parent_dirs(void) {
  int inode_index;

  if (memfs_mkdir_at(0, "/bin") != 0) {
    inode_index = memfs_open_at(0, "/bin", O_RDONLY);
    if (inode_index < 0 || !memfs_is_dir(inode_index)) {
      return -1;
    }
  }
  if (memfs_mkdir_at(0, "/.sys") != 0) {
    inode_index = memfs_open_at(0, "/.sys", O_RDONLY);
    if (inode_index < 0 || !memfs_is_dir(inode_index)) {
      return -1;
    }
  }
  return 0;
}

int user_program_create_images(void) {
  size_t real_image_count = 5U;

  if (ensure_program_parent_dirs() != 0) {
    return -1;
  }

  for (size_t i = 0; i < real_image_count; i++) {
    uint32_t image_size = 0U;

    if (g_user_programs[i].image == NULL) {
      return -1;
    }
    switch (i) {
    case 0:
      image_size = embed_range_size(g_userprog_echo_image, g_userprog_echo_image_end);
      break;
    case 1:
      image_size = embed_range_size(g_userprog_spin_image, g_userprog_spin_image_end);
      break;
    case 2:
      image_size = embed_range_size(g_userprog_cat_image, g_userprog_cat_image_end);
      break;
    case 3:
      image_size = embed_range_size(g_userprog_writefile_image,
                                    g_userprog_writefile_image_end);
      break;
    case 4:
      image_size = embed_range_size(g_userprog_bench_image, g_userprog_bench_image_end);
      break;
    default:
      image_size = 0U;
      break;
    }
    if (image_size == 0U) {
      kprintf("user program image size zero: %s\n", g_user_programs[i].path);
      return -1;
    }
    if (memfs_write_file_at(0, g_user_programs[i].path, g_user_programs[i].image,
                            image_size) != 0) {
      kprintf("user program image write failed: path=%s size=%d\n",
              g_user_programs[i].path, (int)image_size);
      return -1;
    }
  }

  return 0;
}

int user_spawn_program(const char *prog, int argc, const char *const argv[]) {
  const struct user_program_spec *spec = NULL;
  const char *path;
  int parent_pid;

  if (prog == NULL) {
    return -1;
  }

  if (prog[0] == '/') {
    spec = find_user_program_by_path(prog);
    path = prog;
  } else {
    spec = find_user_program_by_name(prog);
    path = spec != NULL ? spec->path : prog;
  }

  parent_pid = proc_current_pid();
  if (spec != NULL && spec->image != NULL) {
    return proc_spawn_image(path, spec->name, spec->priority, spec->flags,
                            parent_pid, argc, argv);
  }

  return user_spawn_builtin_program(prog, argc, argv);
}
