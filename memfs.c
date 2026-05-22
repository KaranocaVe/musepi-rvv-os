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

static int memfs_name_equal(const char *lhs, const char *rhs) {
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

static int memfs_name_len(const char *name) {
  int len = 0;

  if (name == NULL) {
    return 0;
  }
  while (name[len] != '\0') {
    len++;
  }
  return len;
}

static void memfs_inode_reset(struct memfs_inode *inode) {
  uint8_t *bytes;

  if (inode == NULL) {
    return;
  }

  bytes = (uint8_t *)inode;
  for (size_t i = 0; i < sizeof(*inode); i++) {
    bytes[i] = 0;
  }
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

    if (child >= 0 && child < MEMFS_MAX_INODES &&
        g_memfs_inodes[child].used &&
        memfs_name_equal(g_memfs_inodes[child].name, name)) {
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
      memfs_name_equal(component, ".")) {
    return current;
  }
  if (memfs_name_equal(component, "..")) {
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

