#include "os.h"

/*
 * 这些符号由 mem.S 导出，值来自链接脚本中记录的内存布局。
 */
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
#define PAGE_SHIFT 12U
#define HEAP_REGION_ALIGN PAGE_SIZE
#define KMALLOC_ALIGN 4U

#define PAGE_TAKEN_FLAG      ((uint8_t)(1U << 0))
#define PAGE_BLOCK_END_FLAG  ((uint8_t)(1U << 1))

#define BLOCK_USED_FLAG ((uint32_t)1U)
#define BLOCK_TAG_SIZE ((uint32_t)sizeof(uint32_t))
#define BLOCK_OVERHEAD (BLOCK_TAG_SIZE * 2U)
#define BLOCK_MIN_SIZE (BLOCK_OVERHEAD + KMALLOC_ALIGN)

/*
 * 每个可分配页对应一个描述符，放在堆开头的管理区中。
 */
struct PageMeta {
	uint8_t flags;
};

static ptr_t g_alloc_start = 0;
static ptr_t g_alloc_end = 0;
static uint32_t g_total_pages = 0;

static ptr_t g_heap_start = 0;
static ptr_t g_heap_end = 0;
static uint32_t g_heap_size = 0;

static inline ptr_t align_up(ptr_t value, uint32_t alignment)
{
	ptr_t mask = (ptr_t)(alignment - 1U);
	return (value + mask) & ~mask;
}

static inline uint32_t align_down_u32(uint32_t value, uint32_t alignment)
{
	return value & ~(alignment - 1U);
}

static inline uint32_t *heap_word(ptr_t address)
{
	return (uint32_t *)address;
}

static inline uint32_t block_tag(ptr_t block)
{
	return *heap_word(block);
}

static inline uint32_t block_size(ptr_t block)
{
	return block_tag(block) & ~BLOCK_USED_FLAG;
}

static inline int block_is_used(ptr_t block)
{
	return (block_tag(block) & BLOCK_USED_FLAG) != 0;
}

static inline ptr_t block_payload(ptr_t block)
{
	return block + BLOCK_TAG_SIZE;
}

static inline ptr_t block_next(ptr_t block)
{
	ptr_t next = block + block_size(block);

	if (next >= g_heap_end) {
		return 0;
	}

	return next;
}

static inline void block_write(ptr_t block, uint32_t size, int used)
{
	uint32_t tag = size | (used ? BLOCK_USED_FLAG : 0U);

	*heap_word(block) = tag;
	*heap_word(block + size - BLOCK_TAG_SIZE) = tag;
}

static ptr_t find_fit(uint32_t required_size)
{
	ptr_t block = g_heap_start;

	while (block && block < g_heap_end) {
		uint32_t size = block_size(block);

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

static void split_block(ptr_t block, uint32_t required_size)
{
	uint32_t current_size = block_size(block);
	uint32_t remaining_size = current_size - required_size;

	if (remaining_size >= BLOCK_MIN_SIZE) {
		block_write(block, required_size, 1);
		block_write(block + required_size, remaining_size, 0);
		return;
	}

	block_write(block, current_size, 1);
}

static inline struct PageMeta *page_meta_base(void)
{
	return (struct PageMeta *)HEAP_START;
}

static inline struct PageMeta *page_meta_at(uint32_t index)
{
	return page_meta_base() + index;
}

static inline void page_meta_clear(struct PageMeta *meta)
{
	meta->flags = 0;
}

static inline int page_meta_is_free(const struct PageMeta *meta)
{
	return (meta->flags & PAGE_TAKEN_FLAG) == 0;
}

static inline int page_meta_is_block_end(const struct PageMeta *meta)
{
	return (meta->flags & PAGE_BLOCK_END_FLAG) != 0;
}

static inline void page_meta_mark(struct PageMeta *meta, uint8_t flags)
{
	meta->flags |= flags;
}

static inline ptr_t align_up_to_page(ptr_t address)
{
	ptr_t mask = PAGE_SIZE - 1;
	return (address + mask) & ~mask;
}

static inline uint32_t reserved_descriptor_pages(void)
{
	/*
	 * 每页 4 KiB，一个描述符 1 字节，
	 * 因此 1 页描述符最多能覆盖 4096 个物理页。
	 */
	return LENGTH_RAM / (PAGE_SIZE << PAGE_SHIFT);
}

/*
 * 初始化按字节分配的内核堆。
 * - 仍把堆起点对齐到页边界，便于在 GDB 中观察地址
 * - 整个堆初始视为一个大空闲块，后续由 kmalloc/kfree 切分和回收
 */
void page_init(void)
{
	ptr_t heap_aligned_start = align_up(HEAP_START, HEAP_REGION_ALIGN);
	uint32_t skipped_bytes = (uint32_t)(heap_aligned_start - HEAP_START);
	uint32_t usable_bytes;

	if (skipped_bytes >= HEAP_SIZE) {
		panic("heap layout is invalid");
	}

	usable_bytes = align_down_u32(HEAP_SIZE - skipped_bytes, KMALLOC_ALIGN);
	if (usable_bytes < BLOCK_MIN_SIZE) {
		panic("heap is too small for kmalloc");
	}

	g_heap_start = heap_aligned_start;
	g_heap_size = usable_bytes;
	g_heap_end = g_heap_start + g_heap_size;

	block_write(g_heap_start, g_heap_size, 0);

	printf("heap start = %p (aligned %p), heap size = 0x%lx,\n"
	       "usable bytes = %d\n",
	       HEAP_START, heap_aligned_start, HEAP_SIZE, g_heap_size);

	printf("TEXT:   %p -> %p\n", TEXT_START, TEXT_END);
	printf("RODATA: %p -> %p\n", RODATA_START, RODATA_END);
	printf("DATA:   %p -> %p\n", DATA_START, DATA_END);
	printf("BSS:    %p -> %p\n", BSS_START, BSS_END);
	printf("HEAP:   %p -> %p\n", g_heap_start, g_heap_end);
}

/*
 * 分配连续的 npages 个物理页。
 * 返回值是这段连续页的起始地址；分配失败时返回 NULL。
 */
void *page_alloc(int npages)
{
	if (npages <= 0 || (uint32_t)npages > g_total_pages) {
		return NULL;
	}

	for (uint32_t start = 0; start + (uint32_t)npages <= g_total_pages; start++) {
		int found = 1;

		for (int offset = 0; offset < npages; offset++) {
			if (!page_meta_is_free(page_meta_at(start + (uint32_t)offset))) {
				found = 0;
				break;
			}
		}

		if (!found) {
			continue;
		}

		for (int offset = 0; offset < npages; offset++) {
			page_meta_mark(page_meta_at(start + (uint32_t)offset), PAGE_TAKEN_FLAG);
		}
		page_meta_mark(page_meta_at(start + (uint32_t)npages - 1), PAGE_BLOCK_END_FLAG);

		return (void *)(g_alloc_start + start * PAGE_SIZE);
	}

	return NULL;
}

/*
 * 释放一段由 page_alloc 返回的连续页。
 */
void page_free(void *p)
{
	ptr_t address = (ptr_t)p;

	if (!p || address < g_alloc_start || address >= g_alloc_end) {
		return;
	}

	struct PageMeta *meta =
		page_meta_at((address - g_alloc_start) / PAGE_SIZE);

	while (!page_meta_is_free(meta)) {
		int block_end = page_meta_is_block_end(meta);
		page_meta_clear(meta);
		if (block_end) {
			break;
		}
		meta++;
	}
}
