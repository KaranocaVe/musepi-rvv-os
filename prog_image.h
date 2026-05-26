#ifndef __PROG_IMAGE_H__
#define __PROG_IMAGE_H__

#include "types.h"

#define PROG_IMAGE_MAGIC 0x4d505047U
#define PROG_IMAGE_VERSION 1U

struct prog_image_header {
  uint32_t magic;
  uint16_t version;
  uint16_t flags;
  uint32_t entry_offset;
  uint32_t image_size;
  uint32_t memory_size;
  uint32_t reserved0;
  uint32_t reserved1;
};

#define PROG_IMAGE_FLAG_VECTOR 0x1U
#define PROG_IMAGE_FLAG_COMPUTE_BOUND 0x2U
#define PROG_IMAGE_FLAG_MEMORY_BOUND 0x4U

#define PROG_SYMBOL_NAME_MAX 31U

struct prog_symbol_entry {
  uint32_t value;
  uint32_t size;
  char name[PROG_SYMBOL_NAME_MAX + 1U];
};

#endif // __PROG_IMAGE_H__
