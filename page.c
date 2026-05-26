#include "os.h"

// 这些符号由 mem.S 导出，值来自链接脚本中记录的内存布局。
extern ptr_t TEXT_START;
extern ptr_t TEXT_END;
extern ptr_t DATA_START;
extern ptr_t DATA_END;
extern ptr_t RODATA_START;
extern ptr_t RODATA_END;
extern ptr_t BSS_START;
extern ptr_t BSS_END;
extern ptr_t HEAP_START;
extern ptr_t HEAP_SIZE;

#define PAGE_SIZE 4096U
#define HEAP_REGION_ALIGN PAGE_SIZE
#define KMALLOC_ALIGN ((ptr_t)sizeof(ptr_t))

#define BLOCK_USED_FLAG ((ptr_t)1U)
#define BLOCK_TAG_SIZE ((ptr_t)sizeof(ptr_t))
#define BLOCK_OVERHEAD (BLOCK_TAG_SIZE * 2U)
#define BLOCK_MIN_SIZE (BLOCK_OVERHEAD + KMALLOC_ALIGN)

static ptr_t g_heap_start = 0;
static ptr_t g_heap_end = 0;
static ptr_t g_heap_size = 0;

// 将 value 向上对齐到 alignment 边界。
static inline ptr_t align_up(ptr_t value, ptr_t alignment) {
  ptr_t mask = (ptr_t)(alignment - 1U);
  return (value + mask) & ~mask;
}

// 将机器字大小的整数向下对齐到 alignment 边界。
static inline ptr_t align_down_word(ptr_t value, ptr_t alignment) {
  return value & ~(alignment - 1U);
}

// 把堆内地址解释为机器字边界标记指针。
static inline ptr_t *heap_word(ptr_t address) { return (ptr_t *)address; }

// 读取内存块头部标记。
static inline ptr_t block_tag(ptr_t block) { return *heap_word(block); }

// 返回内存块大小，不包含 used 标志位。
static inline ptr_t block_size(ptr_t block) {
  return block_tag(block) & ~BLOCK_USED_FLAG;
}

// 判断内存块是否已分配。
static inline int block_is_used(ptr_t block) {
  return (block_tag(block) & BLOCK_USED_FLAG) != 0;
}

// 返回内存块可交给调用者使用的 payload 地址。
static inline ptr_t block_payload(ptr_t block) {
  return block + BLOCK_TAG_SIZE;
}

// 返回下一个物理相邻内存块地址；越过堆尾时返回 0。
static inline ptr_t block_next(ptr_t block) {
  ptr_t next = block + block_size(block);

  if (next >= g_heap_end) {
    return 0;
  }

  return next;
}

// 返回前一个物理相邻内存块地址；无法验证时返回 0。
static inline ptr_t block_prev(ptr_t block) {
  if (block == g_heap_start) {
    return 0;
  }

  ptr_t prev_size = *heap_word(block - BLOCK_TAG_SIZE) & ~BLOCK_USED_FLAG;

  if (prev_size < BLOCK_OVERHEAD ||
      prev_size > (block - g_heap_start)) {
    return 0;
  }

  return block - prev_size;
}

// 同时写入块头和块尾边界标记。
static inline void block_write(ptr_t block, ptr_t size, int used) {
  ptr_t tag = size | (used ? BLOCK_USED_FLAG : 0U);

  *heap_word(block) = tag;
  *heap_word(block + size - BLOCK_TAG_SIZE) = tag;
}

// 校验块地址、大小和尾部标记是否一致。
static inline int block_is_valid(ptr_t block) {
  ptr_t tag;
  ptr_t size;

  if (block < g_heap_start || block + BLOCK_OVERHEAD > g_heap_end) {
    return 0;
  }

  tag = block_tag(block);
  size = tag & ~BLOCK_USED_FLAG;

  if (size < BLOCK_OVERHEAD || (size & (KMALLOC_ALIGN - 1U)) != 0) {
    return 0;
  }

  if (block + size > g_heap_end) {
    return 0;
  }

  return *heap_word(block + size - BLOCK_TAG_SIZE) == tag;
}

// 使用 first-fit 策略查找可容纳 required_size 的空闲块。
static ptr_t find_fit(ptr_t required_size) {
  ptr_t block = g_heap_start;

  while (block && block < g_heap_end) {
    ptr_t size = block_size(block);

    if (size == 0) {
      return 0;
    }

    if (!block_is_used(block) && size >= required_size) {
      return block;
    }

    block = block_next(block);
  }

  return 0;
}

// 按 required_size 分裂块；剩余空间过小时直接分配整个块。
static void split_block(ptr_t block, ptr_t required_size) {
  ptr_t current_size = block_size(block);
  ptr_t remaining_size = current_size - required_size;

  if (remaining_size >= BLOCK_MIN_SIZE) {
    block_write(block, required_size, 1);
    block_write(block + required_size, remaining_size, 0);
    return;
  }

  block_write(block, current_size, 1);
}

// 与前后相邻空闲块合并，并返回合并后的块起点。
static ptr_t coalesce_block(ptr_t block) {
  ptr_t next = block_next(block);
  ptr_t prev;

  if (next && block_is_valid(next) && !block_is_used(next)) {
    block_write(block, block_size(block) + block_size(next), 0);
  }

  prev = block_prev(block);
  if (prev && block_is_valid(prev) && !block_is_used(prev)) {
    block_write(prev, block_size(prev) + block_size(block), 0);
    block = prev;
  }

  next = block_next(block);
  if (next && block_is_valid(next) && !block_is_used(next)) {
    block_write(block, block_size(block) + block_size(next), 0);
  }

  return block;
}

// 初始化按字节分配的内核堆。
// 堆起点仍对齐到页边界，便于在 GDB 中观察地址；整个堆初始视为一个
// 大空闲块，由 kmalloc/kfree 负责切分和合并。
void page_init(void) {
  ptr_t heap_aligned_start = align_up(HEAP_START, HEAP_REGION_ALIGN);
  ptr_t skipped_bytes = heap_aligned_start - HEAP_START;
  ptr_t usable_bytes;

  if (skipped_bytes >= HEAP_SIZE) {
    panic("heap layout is invalid");
  }

  usable_bytes = align_down_word(HEAP_SIZE - skipped_bytes, KMALLOC_ALIGN);
  if (usable_bytes < BLOCK_MIN_SIZE) {
    panic("heap is too small for kmalloc");
  }

  g_heap_start = heap_aligned_start;
  g_heap_size = usable_bytes;
  g_heap_end = g_heap_start + g_heap_size;

  block_write(g_heap_start, g_heap_size, 0);

  kprintf("heap start = %p (aligned %p), heap size = 0x%lx,\n"
          "usable bytes = %d\n",
          (unsigned long)HEAP_START, (unsigned long)heap_aligned_start,
          (unsigned long)HEAP_SIZE, (int)g_heap_size);

  kprintf("TEXT:   %p -> %p\n", (unsigned long)TEXT_START,
          (unsigned long)TEXT_END);
  kprintf("RODATA: %p -> %p\n", (unsigned long)RODATA_START,
          (unsigned long)RODATA_END);
  kprintf("DATA:   %p -> %p\n", (unsigned long)DATA_START,
          (unsigned long)DATA_END);
  kprintf("BSS:    %p -> %p\n", (unsigned long)BSS_START,
          (unsigned long)BSS_END);
  kprintf("HEAP:   %p -> %p\n", (unsigned long)g_heap_start,
          (unsigned long)g_heap_end);
}

// 分配 size 字节内核堆内存，失败时返回 NULL。
void *kmalloc(size_t size) {
  ptr_t payload_size;
  ptr_t required_size;
  ptr_t max_payload_size;
  ptr_t block;

  if (size == 0) {
    return NULL;
  }

  if (g_heap_size <= BLOCK_OVERHEAD) {
    return NULL;
  }

  max_payload_size = g_heap_size - BLOCK_OVERHEAD;
  if (size > (size_t)max_payload_size) {
    return NULL;
  }

  payload_size = align_up((ptr_t)size, KMALLOC_ALIGN);
  if (payload_size > max_payload_size) {
    return NULL;
  }

  required_size = payload_size + BLOCK_OVERHEAD;
  block = find_fit(required_size);

  if (!block) {
    return NULL;
  }

  split_block(block, required_size);
  return (void *)block_payload(block);
}

// 释放 kmalloc 返回的指针；非法指针会被忽略。
void kfree(void *ptr) {
  ptr_t payload = (ptr_t)ptr;
  ptr_t block;
  ptr_t size;

  if (!ptr || payload < g_heap_start + BLOCK_TAG_SIZE ||
      payload >= g_heap_end) {
    return;
  }

  block = payload - BLOCK_TAG_SIZE;
  if (!block_is_valid(block) || !block_is_used(block)) {
    return;
  }

  size = block_size(block);
  block_write(block, size, 0);
  coalesce_block(block);
}

// 简单碎片化测试，验证释放后大块分配能复用合并后的空间。
void kmalloc_fragmentation_test(void) {
  enum { BLOCK_COUNT = 50, BLOCK_SIZE = 64 };

  void *blocks[BLOCK_COUNT];
  void *large_block;

  kprintf("\n=== Fragmentation Test ===\n");
  kprintf("Step 1: Allocating 50 blocks (64 bytes)...\n");

  for (int i = 0; i < BLOCK_COUNT; i++) {
    blocks[i] = kmalloc(BLOCK_SIZE);
    if (!blocks[i]) {
      kprintf("Allocation failed at block %d\n", i);
      return;
    }
  }

  kprintf("First Block Addr: %p\n", (unsigned long)blocks[0]);
  kprintf("Last  Block Addr: %p\n", (unsigned long)blocks[BLOCK_COUNT - 1]);

  kprintf("\nStep 2: Freeing ALL 50 blocks...\n");
  for (int i = 0; i < BLOCK_COUNT; i++) {
    kfree(blocks[i]);
  }

  kprintf("\nStep 3: Allocating 1000 bytes...\n");
  large_block = kmalloc(1000);
  kprintf("New Block Addr: %p\n", (unsigned long)large_block);

  if (large_block) {
    kfree(large_block);
  }
}
