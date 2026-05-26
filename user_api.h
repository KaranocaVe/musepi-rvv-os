#ifndef __USER_API_H__
#define __USER_API_H__

#include "types.h"

extern int gethid(unsigned int *hid);
extern int write(const char *buf, unsigned int count);
extern int read(char *buf, unsigned int count);
extern uint64_t getcycle(void);
extern int stats_reset(void);
extern int stats_dump(void);
extern uint64_t user_cycle_now(void);
extern void user_emit_kv_int(const char *key, int value);
extern void user_emit_kv_u64(const char *key, uint64_t value);
extern void user_emit_benchmark_contract_line(
    const char *kernel, const char *variant, uint64_t cycles,
    uint32_t context_switches, uint32_t vector_saves,
    uint32_t vector_restores, uint64_t scheduler_cycles,
    const char *result);
extern void user_emit_stats_contract_probe(const char *label);
extern int printf(const char *fmt, ...);
extern int scanf(const char *fmt, ...);

#endif // __USER_API_H__
