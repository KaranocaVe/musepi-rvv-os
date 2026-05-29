#include "task_runtime.h"

#define USER_PROG_DEFAULT_PRIORITY 8U
#define USER_PROG_HIGH_PRIORITY 4U

struct user_program_spec {
  const char *name;
  const char *path;
  const uint8_t *image;
  const uint8_t *image_end;
  const uint8_t *symtab;
  const uint8_t *symtab_end;
  uint32_t flags;
  uint32_t priority;
};

extern const uint8_t g_userprog_echo_image[];
extern const uint8_t g_userprog_echo_image_end[];
extern const uint8_t g_userprog_echo_symtab[];
extern const uint8_t g_userprog_echo_symtab_end[];
extern const uint8_t g_userprog_spin_image[];
extern const uint8_t g_userprog_spin_image_end[];
extern const uint8_t g_userprog_spin_symtab[];
extern const uint8_t g_userprog_spin_symtab_end[];
extern const uint8_t g_userprog_cat_image[];
extern const uint8_t g_userprog_cat_image_end[];
extern const uint8_t g_userprog_cat_symtab[];
extern const uint8_t g_userprog_cat_symtab_end[];
extern const uint8_t g_userprog_writefile_image[];
extern const uint8_t g_userprog_writefile_image_end[];
extern const uint8_t g_userprog_writefile_symtab[];
extern const uint8_t g_userprog_writefile_symtab_end[];
extern const uint8_t g_userprog_bench_image[];
extern const uint8_t g_userprog_bench_image_end[];
extern const uint8_t g_userprog_bench_symtab[];
extern const uint8_t g_userprog_bench_symtab_end[];
extern const uint8_t g_userprog_hpc_image[];
extern const uint8_t g_userprog_hpc_image_end[];
extern const uint8_t g_userprog_hpc_symtab[];
extern const uint8_t g_userprog_hpc_symtab_end[];
extern const uint8_t g_userprog_schedcmp_image[];
extern const uint8_t g_userprog_schedcmp_image_end[];
extern const uint8_t g_userprog_schedcmp_symtab[];
extern const uint8_t g_userprog_schedcmp_symtab_end[];

static uint32_t embed_range_size(const uint8_t *start, const uint8_t *end) {
  return (uint32_t)(end - start);
}

static const struct user_program_spec g_user_programs[] = {
    {"echo", "/bin/echo", g_userprog_echo_image, g_userprog_echo_image_end,
     g_userprog_echo_symtab, g_userprog_echo_symtab_end, 0U,
     USER_PROG_DEFAULT_PRIORITY},
    {"spin", "/bin/spin", g_userprog_spin_image, g_userprog_spin_image_end,
     g_userprog_spin_symtab, g_userprog_spin_symtab_end, 0U,
     USER_PROG_HIGH_PRIORITY},
    {"cat", "/bin/cat", g_userprog_cat_image, g_userprog_cat_image_end,
     g_userprog_cat_symtab, g_userprog_cat_symtab_end, 0U,
     USER_PROG_DEFAULT_PRIORITY},
    {"writefile", "/bin/writefile", g_userprog_writefile_image,
     g_userprog_writefile_image_end, g_userprog_writefile_symtab,
     g_userprog_writefile_symtab_end, 0U, USER_PROG_DEFAULT_PRIORITY},
    {"bench", "/bin/bench", g_userprog_bench_image, g_userprog_bench_image_end,
     g_userprog_bench_symtab, g_userprog_bench_symtab_end, 0U,
     USER_PROG_DEFAULT_PRIORITY},
    {"hpc", "/bin/hpc", g_userprog_hpc_image, g_userprog_hpc_image_end,
     g_userprog_hpc_symtab, g_userprog_hpc_symtab_end,
     TASK_FLAG_COMPUTE_BOUND | TASK_FLAG_VECTOR, HPC_LAUNCHER_PRIORITY},
    {"schedcmp", "/bin/schedcmp", g_userprog_schedcmp_image,
     g_userprog_schedcmp_image_end, g_userprog_schedcmp_symtab,
     g_userprog_schedcmp_symtab_end, 0U, HPC_LAUNCHER_PRIORITY},
};

static const struct user_program_spec *
find_user_program_by_name(const char *name) {
  for (size_t i = 0; i < sizeof(g_user_programs) / sizeof(g_user_programs[0]);
       i++) {
    if (util_str_eq(name, g_user_programs[i].name)) {
      return &g_user_programs[i];
    }
  }
  return NULL;
}

static const struct user_program_spec *
find_user_program_by_path(const char *path) {
  for (size_t i = 0; i < sizeof(g_user_programs) / sizeof(g_user_programs[0]);
       i++) {
    if (util_str_eq(path, g_user_programs[i].path)) {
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
  return 0;
}

int user_program_create_images(void) {
  size_t real_image_count =
      sizeof(g_user_programs) / sizeof(g_user_programs[0]);

  if (ensure_program_parent_dirs() != 0) {
    return -1;
  }

  for (size_t i = 0; i < real_image_count; i++) {
    uint32_t image_size = 0U;

    if (g_user_programs[i].image == NULL ||
        g_user_programs[i].image_end == NULL) {
      return -1;
    }
    image_size = embed_range_size(g_user_programs[i].image,
                                  g_user_programs[i].image_end);
    if (image_size == 0U) {
      kprintf("user program image size zero: %s\n", g_user_programs[i].path);
      return -1;
    }
    if (memfs_write_file_at(0, g_user_programs[i].path,
                            g_user_programs[i].image, image_size) != 0) {
      kprintf("user program image write failed: path=%s size=%d\n",
              g_user_programs[i].path, (int)image_size);
      return -1;
    }
  }

  return 0;
}

int user_program_lookup_symtab(const char *path, const uint8_t **symtab_out,
                               uint32_t *size_out, const char **name_out) {
  const struct user_program_spec *spec;

  if (path == NULL) {
    return -1;
  }

  spec = find_user_program_by_path(path);
  if (spec == NULL) {
    return -1;
  }
  if (symtab_out != NULL) {
    *symtab_out = spec->symtab;
  }
  if (size_out != NULL) {
    *size_out = (spec->symtab != NULL && spec->symtab_end != NULL)
                    ? embed_range_size(spec->symtab, spec->symtab_end)
                    : 0U;
  }
  if (name_out != NULL) {
    *name_out = spec->name;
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
    uint32_t symtab_size =
        spec->symtab != NULL && spec->symtab_end != NULL
            ? embed_range_size(spec->symtab, spec->symtab_end)
            : 0U;

    return proc_spawn_image(path, spec->name, spec->priority, spec->flags,
                            parent_pid, argc, argv, spec->symtab, symtab_size);
  }

  return -1;
}
