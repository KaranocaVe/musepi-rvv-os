#include "os.h"

#define MEMFS_MAX_CHILDREN 32

struct memfs_inode {
  int used;
  int type;
  int parent;
  char name[MEMFS_NAME_MAX + 1];
  int size;
  char *data;
  int child_count;
  int children[MEMFS_MAX_CHILDREN];
};

static struct memfs_inode g_memfs_inodes[MEMFS_MAX_INODES];
static struct spinlock g_memfs_lock;

static void memfs_copy_name(char *dst, const char *src) {
  int i = 0;

  if (dst == NULL) {
    return;
  }
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }

  while (src[i] != '\0' && i < MEMFS_NAME_MAX) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static void memfs_inode_reset(struct memfs_inode *inode) {
  if (inode == NULL) {
    return;
  }
  util_zero(inode, sizeof(*inode));
  inode->parent = -1;
  for (int i = 0; i < MEMFS_MAX_CHILDREN; i++) {
    inode->children[i] = -1;
  }
}

static int memfs_alloc_inode_locked(void) {
  for (int i = 0; i < MEMFS_MAX_INODES; i++) {
    if (!g_memfs_inodes[i].used) {
      memfs_inode_reset(&g_memfs_inodes[i]);
      g_memfs_inodes[i].used = 1;
      return i;
    }
  }

  return -1;
}

static int memfs_find_child_locked(int dir_inode, const char *name) {
  struct memfs_inode *dir;

  if (dir_inode < 0 || dir_inode >= MEMFS_MAX_INODES || name == NULL) {
    return -1;
  }

  dir = &g_memfs_inodes[dir_inode];
  if (!dir->used || dir->type != MEMFS_TYPE_DIR) {
    return -1;
  }

  for (int i = 0; i < dir->child_count; i++) {
    int child = dir->children[i];

    if (child >= 0 && child < MEMFS_MAX_INODES && g_memfs_inodes[child].used &&
        util_str_eq(g_memfs_inodes[child].name, name)) {
      return child;
    }
  }

  return -1;
}

static int memfs_add_child_locked(int dir_inode, int child_inode) {
  struct memfs_inode *dir;

  if (dir_inode < 0 || dir_inode >= MEMFS_MAX_INODES || child_inode < 0 ||
      child_inode >= MEMFS_MAX_INODES) {
    return -1;
  }

  dir = &g_memfs_inodes[dir_inode];
  if (!dir->used || dir->type != MEMFS_TYPE_DIR) {
    return -1;
  }
  if (dir->child_count >= MEMFS_MAX_CHILDREN) {
    return -1;
  }

  dir->children[dir->child_count] = child_inode;
  dir->child_count++;
  g_memfs_inodes[child_inode].parent = dir_inode;
  return 0;
}

static int memfs_remove_child_locked(int dir_inode, int child_inode) {
  struct memfs_inode *dir;

  if (dir_inode < 0 || dir_inode >= MEMFS_MAX_INODES || child_inode < 0 ||
      child_inode >= MEMFS_MAX_INODES) {
    return -1;
  }

  dir = &g_memfs_inodes[dir_inode];
  if (!dir->used || dir->type != MEMFS_TYPE_DIR) {
    return -1;
  }

  for (int i = 0; i < dir->child_count; i++) {
    if (dir->children[i] == child_inode) {
      for (int j = i + 1; j < dir->child_count; j++) {
        dir->children[j - 1] = dir->children[j];
      }
      dir->child_count--;
      if (dir->child_count < MEMFS_MAX_CHILDREN) {
        dir->children[dir->child_count] = -1;
      }
      return 0;
    }
  }

  return -1;
}

static int memfs_resolve_component_locked(int current, const char *component) {
  if (component == NULL || component[0] == '\0' ||
      util_str_eq(component, ".")) {
    return current;
  }
  if (util_str_eq(component, "..")) {
    if (current <= 0) {
      return 0;
    }
    return g_memfs_inodes[current].parent >= 0 ? g_memfs_inodes[current].parent
                                               : 0;
  }
  return memfs_find_child_locked(current, component);
}

static int memfs_path_parent_locked(int cwd_inode, const char *path,
                                    int *out_parent, char *out_leaf) {
  int current;
  int i = 0;
  int leaf_len = 0;
  int saw_component = 0;

  if (path == NULL || out_parent == NULL || out_leaf == NULL) {
    return -1;
  }

  current = (path[0] == '/') ? 0 : cwd_inode;
  while (path[i] == '/') {
    i++;
  }

  while (path[i] != '\0') {
    char component[MEMFS_NAME_MAX + 1];
    int comp_len = 0;
    int end_of_path;

    while (path[i] != '/' && path[i] != '\0') {
      if (comp_len >= MEMFS_NAME_MAX) {
        return -1;
      }
      component[comp_len++] = path[i++];
    }
    component[comp_len] = '\0';
    while (path[i] == '/') {
      i++;
    }
    end_of_path = path[i] == '\0';
    saw_component = 1;
    if (end_of_path) {
      memfs_copy_name(out_leaf, component);
      *out_parent = current;
      return 0;
    }

    current = memfs_resolve_component_locked(current, component);
    if (current < 0 || !g_memfs_inodes[current].used ||
        g_memfs_inodes[current].type != MEMFS_TYPE_DIR) {
      return -1;
    }
  }

  if (!saw_component) {
    out_leaf[0] = '\0';
    *out_parent = current;
    return 0;
  }

  (void)leaf_len;
  return -1;
}

static int memfs_resolve_path_locked(int cwd_inode, const char *path) {
  int current;
  int i = 0;

  if (path == NULL || path[0] == '\0') {
    return -1;
  }

  current = (path[0] == '/') ? 0 : cwd_inode;
  while (path[i] == '/') {
    i++;
  }
  if (path[i] == '\0') {
    return 0;
  }

  while (path[i] != '\0') {
    char component[MEMFS_NAME_MAX + 1];
    int comp_len = 0;

    while (path[i] != '/' && path[i] != '\0') {
      if (comp_len >= MEMFS_NAME_MAX) {
        return -1;
      }
      component[comp_len++] = path[i++];
    }
    component[comp_len] = '\0';
    current = memfs_resolve_component_locked(current, component);
    if (current < 0) {
      return -1;
    }
    while (path[i] == '/') {
      i++;
    }
  }

  return current;
}

static int memfs_create_inode_locked(int parent, const char *name, int type) {
  int inode_index;

  if (parent < 0 || parent >= MEMFS_MAX_INODES || name == NULL ||
      name[0] == '\0' || util_str_len(name) > MEMFS_NAME_MAX) {
    return -1;
  }
  if (memfs_find_child_locked(parent, name) >= 0) {
    return -1;
  }

  inode_index = memfs_alloc_inode_locked();
  if (inode_index < 0) {
    return -1;
  }

  g_memfs_inodes[inode_index].type = type;
  memfs_copy_name(g_memfs_inodes[inode_index].name, name);
  if (memfs_add_child_locked(parent, inode_index) != 0) {
    memfs_inode_reset(&g_memfs_inodes[inode_index]);
    return -1;
  }
  return inode_index;
}

void memfs_init(void) {
  spinlock_init(&g_memfs_lock);
  for (int i = 0; i < MEMFS_MAX_INODES; i++) {
    memfs_inode_reset(&g_memfs_inodes[i]);
  }

  g_memfs_inodes[0].used = 1;
  g_memfs_inodes[0].type = MEMFS_TYPE_DIR;
  g_memfs_inodes[0].parent = 0;
  g_memfs_inodes[0].name[0] = '/';
  g_memfs_inodes[0].name[1] = '\0';
}

int memfs_lookup_at(int cwd_inode, const char *path) {
  int inode_index;

  spin_lock(&g_memfs_lock);
  inode_index = memfs_resolve_path_locked(cwd_inode, path);
  if (inode_index < 0 || !g_memfs_inodes[inode_index].used) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  if (g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE &&
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_DIR) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  spin_unlock(&g_memfs_lock);
  return inode_index;
}

int memfs_create_file_at(int cwd_inode, const char *path) {
  int parent;
  int inode_index;
  char leaf[MEMFS_NAME_MAX + 1];

  spin_lock(&g_memfs_lock);
  if (memfs_path_parent_locked(cwd_inode, path, &parent, leaf) != 0 ||
      leaf[0] == '\0') {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  inode_index = memfs_find_child_locked(parent, leaf);
  if (inode_index < 0) {
    inode_index = memfs_create_inode_locked(parent, leaf, MEMFS_TYPE_FILE);
  }
  if (inode_index < 0 || !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  spin_unlock(&g_memfs_lock);
  return inode_index;
}

int memfs_truncate_inode(int inode_index) {
  spin_lock(&g_memfs_lock);
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  if (g_memfs_inodes[inode_index].data != NULL) {
    kfree(g_memfs_inodes[inode_index].data);
    g_memfs_inodes[inode_index].data = NULL;
  }
  g_memfs_inodes[inode_index].size = 0;
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_open_at(int cwd_inode, const char *path, int flags) {
  int inode_index;

  if (path == NULL) {
    return -1;
  }

  inode_index = memfs_lookup_at(cwd_inode, path);
  if (inode_index < 0 && (flags & O_CREATE) != 0) {
    inode_index = memfs_create_file_at(cwd_inode, path);
  }
  if (inode_index < 0) {
    return -1;
  }
  if ((flags & O_TRUNC) != 0 && memfs_is_dir(inode_index) == 0) {
    if (memfs_truncate_inode(inode_index) != 0) {
      return -1;
    }
  }
  return inode_index;
}

int memfs_mkdir_at(int cwd_inode, const char *path) {
  int parent;
  char leaf[MEMFS_NAME_MAX + 1];
  int inode_index;

  spin_lock(&g_memfs_lock);
  if (memfs_path_parent_locked(cwd_inode, path, &parent, leaf) != 0 ||
      leaf[0] == '\0') {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  inode_index = memfs_create_inode_locked(parent, leaf, MEMFS_TYPE_DIR);
  spin_unlock(&g_memfs_lock);
  return inode_index >= 0 ? 0 : -1;
}

int memfs_unlink_at(int cwd_inode, const char *path) {
  int inode_index;
  int parent;

  spin_lock(&g_memfs_lock);
  inode_index = memfs_resolve_path_locked(cwd_inode, path);
  if (inode_index <= 0 || !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  parent = g_memfs_inodes[inode_index].parent;
  if (parent < 0 || memfs_remove_child_locked(parent, inode_index) != 0) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  if (g_memfs_inodes[inode_index].data != NULL) {
    kfree(g_memfs_inodes[inode_index].data);
  }
  memfs_inode_reset(&g_memfs_inodes[inode_index]);
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_chdir_at(int cwd_inode, const char *path, int *out_inode) {
  int inode_index;

  if (out_inode == NULL) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  inode_index = memfs_resolve_path_locked(cwd_inode, path);
  if (inode_index < 0 || !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_DIR) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  *out_inode = inode_index;
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_stat_at(int cwd_inode, const char *path, struct stat *out) {
  int inode_index;

  if (out == NULL) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  inode_index = memfs_resolve_path_locked(cwd_inode, path);
  if (inode_index < 0 || !g_memfs_inodes[inode_index].used) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  out->type = g_memfs_inodes[inode_index].type;
  out->size = g_memfs_inodes[inode_index].size;
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_stat_inode(int inode_index, struct stat *out) {
  if (out == NULL) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  out->type = g_memfs_inodes[inode_index].type;
  out->size = g_memfs_inodes[inode_index].size;
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_format_path(int cwd_inode, char *buf, uint32_t cap) {
  int stack[MEMFS_MAX_INODES];
  int depth = 0;
  int inode = cwd_inode;
  uint32_t pos = 0U;

  if (buf == NULL || cap == 0U) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  if (inode < 0 || inode >= MEMFS_MAX_INODES || !g_memfs_inodes[inode].used) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  if (inode == 0) {
    if (cap < 2U) {
      spin_unlock(&g_memfs_lock);
      return -1;
    }
    buf[0] = '/';
    buf[1] = '\0';
    spin_unlock(&g_memfs_lock);
    return 0;
  }

  while (inode > 0 && depth < MEMFS_MAX_INODES) {
    stack[depth++] = inode;
    inode = g_memfs_inodes[inode].parent;
  }

  if (cap < 2U) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  buf[pos++] = '/';
  for (int i = depth - 1; i >= 0; i--) {
    const char *name = g_memfs_inodes[stack[i]].name;
    int j = 0;

    while (name[j] != '\0') {
      if (pos + 1U >= cap) {
        spin_unlock(&g_memfs_lock);
        return -1;
      }
      buf[pos++] = name[j++];
    }
    if (i != 0) {
      if (pos + 1U >= cap) {
        spin_unlock(&g_memfs_lock);
        return -1;
      }
      buf[pos++] = '/';
    }
  }
  buf[pos] = '\0';
  spin_unlock(&g_memfs_lock);
  return 0;
}

int memfs_file_read(int inode_index, int *offset, char *buf, uint32_t count) {
  int readable;
  int start;

  if (offset == NULL || buf == NULL || count == 0U) {
    return 0;
  }

  spin_lock(&g_memfs_lock);
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  start = *offset;
  if (start < 0) {
    start = 0;
  }
  if (start >= g_memfs_inodes[inode_index].size) {
    spin_unlock(&g_memfs_lock);
    return 0;
  }

  readable = g_memfs_inodes[inode_index].size - start;
  if ((uint32_t)readable > count) {
    readable = (int)count;
  }
  for (int i = 0; i < readable; i++) {
    buf[i] = g_memfs_inodes[inode_index].data[start + i];
  }
  *offset = start + readable;
  spin_unlock(&g_memfs_lock);
  return readable;
}

int memfs_file_write(int inode_index, int *offset, const char *buf,
                     uint32_t count, int truncate_on_first_write) {
  int start;
  int end;
  char *new_data;

  if (offset == NULL || buf == NULL) {
    return -1;
  }
  if (count == 0U) {
    return 0;
  }

  spin_lock(&g_memfs_lock);
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  start = *offset;
  if (start < 0) {
    start = 0;
  }
  if (truncate_on_first_write && start == 0) {
    if (g_memfs_inodes[inode_index].data != NULL) {
      kfree(g_memfs_inodes[inode_index].data);
      g_memfs_inodes[inode_index].data = NULL;
    }
    g_memfs_inodes[inode_index].size = 0;
  }

  end = start + (int)count;
  if (end > MEMFS_FILE_MAX_SIZE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  if (end > g_memfs_inodes[inode_index].size) {
    new_data = kmalloc((size_t)end);
    if (new_data == NULL) {
      spin_unlock(&g_memfs_lock);
      return -1;
    }
    for (int i = 0; i < g_memfs_inodes[inode_index].size; i++) {
      new_data[i] = g_memfs_inodes[inode_index].data[i];
    }
    for (int i = g_memfs_inodes[inode_index].size; i < end; i++) {
      new_data[i] = 0;
    }
    if (g_memfs_inodes[inode_index].data != NULL) {
      kfree(g_memfs_inodes[inode_index].data);
    }
    g_memfs_inodes[inode_index].data = new_data;
    g_memfs_inodes[inode_index].size = end;
  }

  for (uint32_t i = 0; i < count; i++) {
    g_memfs_inodes[inode_index].data[start + (int)i] = buf[i];
  }
  *offset = end;
  spin_unlock(&g_memfs_lock);
  return (int)count;
}

int memfs_dir_readdir(int inode_index, int *offset, struct dirent *out) {
  struct memfs_inode *dir;
  int child_index;

  if (offset == NULL || out == NULL) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_DIR) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  dir = &g_memfs_inodes[inode_index];
  if (*offset < 0) {
    *offset = 0;
  }
  if (*offset >= dir->child_count) {
    spin_unlock(&g_memfs_lock);
    return 0;
  }

  child_index = dir->children[*offset];
  if (child_index < 0 || child_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[child_index].used) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }

  out->type = g_memfs_inodes[child_index].type;
  memfs_copy_name(out->name, g_memfs_inodes[child_index].name);
  (*offset)++;
  spin_unlock(&g_memfs_lock);
  return 1;
}

int memfs_is_dir(int inode_index) {
  int is_dir = 0;

  spin_lock(&g_memfs_lock);
  if (inode_index >= 0 && inode_index < MEMFS_MAX_INODES &&
      g_memfs_inodes[inode_index].used &&
      g_memfs_inodes[inode_index].type == MEMFS_TYPE_DIR) {
    is_dir = 1;
  }
  spin_unlock(&g_memfs_lock);
  return is_dir;
}

int memfs_write_file_at(int cwd_inode, const char *path, const void *buf,
                        uint32_t count) {
  int inode_index;
  int offset = 0;
  int parent;
  char leaf[MEMFS_NAME_MAX + 1];

  if (path == NULL || (count > 0U && buf == NULL)) {
    return -1;
  }

  spin_lock(&g_memfs_lock);
  inode_index = memfs_resolve_path_locked(cwd_inode, path);
  if (inode_index < 0) {
    if (memfs_path_parent_locked(cwd_inode, path, &parent, leaf) != 0 ||
        leaf[0] == '\0') {
      spin_unlock(&g_memfs_lock);
      return -1;
    }
    inode_index = memfs_create_inode_locked(parent, leaf, MEMFS_TYPE_FILE);
  }
  if (inode_index < 0 || inode_index >= MEMFS_MAX_INODES ||
      !g_memfs_inodes[inode_index].used ||
      g_memfs_inodes[inode_index].type != MEMFS_TYPE_FILE) {
    spin_unlock(&g_memfs_lock);
    return -1;
  }
  if (g_memfs_inodes[inode_index].data != NULL) {
    kfree(g_memfs_inodes[inode_index].data);
    g_memfs_inodes[inode_index].data = NULL;
  }
  g_memfs_inodes[inode_index].size = 0;
  spin_unlock(&g_memfs_lock);

  if (count > 0U && memfs_file_write(inode_index, &offset, (const char *)buf,
                                     count, 1) != (int)count) {
    return -1;
  }
  return 0;
}
