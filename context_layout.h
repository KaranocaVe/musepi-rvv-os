#ifndef __CONTEXT_LAYOUT_H__
#define __CONTEXT_LAYOUT_H__

#define CONTEXT_REG_BYTES (__riscv_xlen / 8)
#define CONTEXT_GPR_SLOT_COUNT 33
#define CONTEXT_GPR_BYTES (CONTEXT_GPR_SLOT_COUNT * CONTEXT_REG_BYTES)

#define RVV_CONTEXT_META_SLOT_COUNT 4
#define RVV_CONTEXT_META_BYTES (RVV_CONTEXT_META_SLOT_COUNT * CONTEXT_REG_BYTES)
#define RVV_CONTEXT_VECTOR_BYTES                                             \
  (RVV_VECTOR_REGISTER_COUNT * RVV_QEMU_VLENB)
#define RVV_CONTEXT_SIZE_BYTES                                               \
  (RVV_CONTEXT_META_BYTES + RVV_CONTEXT_VECTOR_BYTES)

#define CONTEXT_ALIGNMENT_BYTES RVV_QEMU_VLENB
#define CONTEXT_ALIGN_UP(value, alignment)                                   \
  ((((value) + (alignment) - 1U) / (alignment)) * (alignment))
#define CONTEXT_SIZE_BYTES                                                   \
  CONTEXT_ALIGN_UP(CONTEXT_GPR_BYTES + RVV_CONTEXT_SIZE_BYTES,               \
                   CONTEXT_ALIGNMENT_BYTES)

#endif // __CONTEXT_LAYOUT_H__
