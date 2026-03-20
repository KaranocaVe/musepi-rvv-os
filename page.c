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

#define PAGE_SIZE  4096U
#define PAGE_SHIFT 12U

#define PAGE_TAKEN_FLAG      ((uint8_t)(1U << 0))
#define PAGE_BLOCK_END_FLAG  ((uint8_t)(1U << 1))

/*
 * 每个可分配页对应一个描述符，放在堆开头的管理区中。
 */
struct PageMeta {
	uint8_t flags;
};

static ptr_t g_alloc_start = 0;
static ptr_t g_alloc_end = 0;
static uint32_t g_total_pages = 0;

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
 * 初始化页分配器：
 * - 堆最前面保留一小段空间作为页描述符数组
 * - 剩余空间按 4 KiB 页切分，用于 page_alloc/page_free
 */
void page_init(void)
{
	ptr_t heap_aligned_start = align_up_to_page(HEAP_START);
	uint32_t descriptor_pages = reserved_descriptor_pages();

	g_total_pages =
		(HEAP_SIZE - (heap_aligned_start - HEAP_START)) / PAGE_SIZE - descriptor_pages;

	for (uint32_t i = 0; i < g_total_pages; i++) {
		page_meta_clear(page_meta_at(i));
	}

	g_alloc_start = heap_aligned_start + descriptor_pages * PAGE_SIZE;
	g_alloc_end = g_alloc_start + PAGE_SIZE * g_total_pages;

	printf("heap start = %p (aligned %p), heap size = 0x%lx,\n"
	       "reserved pages = %d, allocatable pages = %d\n",
	       HEAP_START, heap_aligned_start, HEAP_SIZE,
	       descriptor_pages, g_total_pages);

	printf("TEXT:   %p -> %p\n", TEXT_START, TEXT_END);
	printf("RODATA: %p -> %p\n", RODATA_START, RODATA_END);
	printf("DATA:   %p -> %p\n", DATA_START, DATA_END);
	printf("BSS:    %p -> %p\n", BSS_START, BSS_END);
	printf("HEAP:   %p -> %p\n", g_alloc_start, g_alloc_end);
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
