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

static inline ptr_t block_prev(ptr_t block)
{
	if (block == g_heap_start) {
		return 0;
	}

	uint32_t prev_size = *heap_word(block - BLOCK_TAG_SIZE) & ~BLOCK_USED_FLAG;

	if (prev_size < BLOCK_OVERHEAD ||
	    prev_size > (uint32_t)(block - g_heap_start)) {
		return 0;
	}

	return block - prev_size;
}

static inline void block_write(ptr_t block, uint32_t size, int used)
{
	uint32_t tag = size | (used ? BLOCK_USED_FLAG : 0U);

	*heap_word(block) = tag;
	*heap_word(block + size - BLOCK_TAG_SIZE) = tag;
}

static inline int block_is_valid(ptr_t block)
{
	uint32_t tag;
	uint32_t size;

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

static ptr_t coalesce_block(ptr_t block)
{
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

void *kmalloc(size_t size)
{
	uint32_t payload_size;
	uint32_t required_size;
	ptr_t block;

	if (size == 0) {
		return NULL;
	}

	payload_size = align_up((uint32_t)size, KMALLOC_ALIGN);
	required_size = payload_size + BLOCK_OVERHEAD;
	block = find_fit(required_size);

	if (!block) {
		return NULL;
	}

	split_block(block, required_size);
	return (void *)block_payload(block);
}

void kfree(void *ptr)
{
	ptr_t payload = (ptr_t)ptr;
	ptr_t block;
	uint32_t size;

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

/*
 * 兼容旧接口，先把页请求转成字节请求。
 */
void *page_alloc(int npages)
{
	if (npages <= 0) {
		return NULL;
	}

	return kmalloc((size_t)npages * PAGE_SIZE);
}

void page_free(void *p)
{
	kfree(p);
}
