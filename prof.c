#include "os.h"

#define PROF_PC_SAMPLE_BUCKETS 64
#define PROF_PC_SAMPLE_NAME_CAP 32U
#define PROF_TRACE_RING_CAP 256U

enum prof_sched_reason {
  PROF_SCHED_REASON_UNKNOWN = 0,
  PROF_SCHED_REASON_BOOT = 1,
  PROF_SCHED_REASON_YIELD = 2,
  PROF_SCHED_REASON_TIMER = 3,
  PROF_SCHED_REASON_BLOCK = 4,
  PROF_SCHED_REASON_EXIT = 5,
};

enum prof_pmu_counter_mask {
  PROF_PMU_BRANCH_MISSES = 1U << 0,
  PROF_PMU_BACKEND_STALLS = 1U << 1,
  PROF_PMU_DCACHE_MISSES = 1U << 2,
  PROF_PMU_ICACHE_MISSES = 1U << 3,
};

struct prof_pc_bucket {
  reg_t pc;
  reg_t symbol_pc;
  uint32_t symbol_size;
  int pid;
  uint32_t samples;
  char symbol[PROF_PC_SAMPLE_NAME_CAP];
  char program[PROC_NAME_MAX];
};

struct prof_trace_event {
  uint64_t cycle;
  int hart;
  int prev_pid;
  int next_pid;
  int prev_task;
  int next_task;
  uint32_t reason;
  reg_t pc;
};

struct prof_hart_stats {
  uint64_t last_cycle;
  uint64_t last_instret;
  uint64_t last_branch_misses;
  uint64_t last_backend_stalls;
  uint64_t last_icache_misses;
  uint64_t last_dcache_misses;
  uint64_t user_cycles;
  uint64_t user_instret;
  uint64_t branch_misses;
  uint64_t backend_stalls;
  uint64_t icache_misses;
  uint64_t dcache_misses;
  uint32_t pmu_enabled_mask;
  uint32_t baseline_pending;
  uint32_t pc_samples;
  struct prof_pc_bucket buckets[PROF_PC_SAMPLE_BUCKETS];
  struct prof_trace_event ring[PROF_TRACE_RING_CAP];
  uint32_t ring_head;
  uint32_t ring_count;
};

struct prof_global_state {
  struct spinlock lock;
  uint32_t initialized;
  uint32_t pending_sched_reason[MAXNUM_CPU];
  struct prof_hart_stats harts[MAXNUM_CPU];
};

static struct prof_global_state g_prof;

static const char *prof_reason_name(uint32_t reason) {
  switch (reason) {
  case PROF_SCHED_REASON_BOOT:
    return "boot";
  case PROF_SCHED_REASON_YIELD:
    return "yield";
  case PROF_SCHED_REASON_TIMER:
    return "timer";
  case PROF_SCHED_REASON_BLOCK:
    return "block";
  case PROF_SCHED_REASON_EXIT:
    return "exit";
  default:
    return "unknown";
  }
}

static void prof_copy_name(char *dst, uint32_t cap, const char *src) {
  uint32_t i = 0U;

  if (dst == NULL || cap == 0U) {
    return;
  }
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }
  while (src[i] != '\0' && i + 1U < cap) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static inline uint64_t prof_read_cycle(void) {
  uint64_t value;

  asm volatile("rdcycle %0" : "=r"(value));
  return value;
}

static inline uint64_t prof_read_instret(void) {
  uint64_t value;

  asm volatile("csrr %0, instret" : "=r"(value));
  return value;
}

static inline uint64_t prof_read_hpmcounter3(void) {
  uint64_t value;

  asm volatile("csrr %0, hpmcounter3" : "=r"(value));
  return value;
}

static inline uint64_t prof_read_hpmcounter4(void) {
  uint64_t value;

  asm volatile("csrr %0, hpmcounter4" : "=r"(value));
  return value;
}

static inline uint64_t prof_read_hpmcounter5(void) {
  uint64_t value;

  asm volatile("csrr %0, hpmcounter5" : "=r"(value));
  return value;
}

static inline uint64_t prof_read_hpmcounter6(void) {
  uint64_t value;

  asm volatile("csrr %0, hpmcounter6" : "=r"(value));
  return value;
}

static void prof_bucket_resolve(struct prof_pc_bucket *bucket) {
  reg_t symbol_pc = 0U;
  uint32_t symbol_size = 0U;
  int pid = -1;
  const char *prog = NULL;

  if (bucket == NULL) {
    return;
  }
  if (proc_find_symbol_for_pc(bucket->pc, bucket->symbol, sizeof(bucket->symbol),
                              &symbol_pc, &symbol_size, &pid, &prog) == 0) {
    bucket->symbol_pc = symbol_pc;
    bucket->symbol_size = symbol_size;
    bucket->pid = pid;
    prof_copy_name(bucket->program, sizeof(bucket->program), prog);
    return;
  }

  bucket->symbol[0] = '\0';
  bucket->program[0] = '\0';
  bucket->symbol_pc = 0U;
  bucket->symbol_size = 0U;
  bucket->pid = -1;
}

static void prof_note_pc_sample_locked(int hart, reg_t pc) {
  struct prof_hart_stats *stats;
  int free_index = -1;

  if (hart < 0 || hart >= MAXNUM_CPU) {
    return;
  }

  stats = &g_prof.harts[hart];
  stats->pc_samples++;
  for (int i = 0; i < PROF_PC_SAMPLE_BUCKETS; i++) {
    if (stats->buckets[i].samples != 0U && stats->buckets[i].pc == pc) {
      stats->buckets[i].samples++;
      return;
    }
    if (free_index < 0 && stats->buckets[i].samples == 0U) {
      free_index = i;
    }
  }

  if (free_index < 0) {
    free_index = 0;
    for (int i = 1; i < PROF_PC_SAMPLE_BUCKETS; i++) {
      if (stats->buckets[i].samples < stats->buckets[free_index].samples) {
        free_index = i;
      }
    }
  }

  util_zero(&stats->buckets[free_index], sizeof(stats->buckets[free_index]));
  stats->buckets[free_index].pc = pc;
  stats->buckets[free_index].samples = 1U;
  prof_bucket_resolve(&stats->buckets[free_index]);
}

static void prof_append_trace_locked(int hart, int prev_task, int next_task,
                                     int prev_pid, int next_pid, uint32_t reason,
                                     reg_t pc) {
  struct prof_hart_stats *stats;
  struct prof_trace_event *event;
  uint32_t slot;

  if (hart < 0 || hart >= MAXNUM_CPU) {
    return;
  }

  stats = &g_prof.harts[hart];
  slot = stats->ring_head % PROF_TRACE_RING_CAP;
  event = &stats->ring[slot];
  event->cycle = prof_read_cycle();
  event->hart = hart;
  event->prev_pid = prev_pid;
  event->next_pid = next_pid;
  event->prev_task = prev_task;
  event->next_task = next_task;
  event->reason = reason;
  event->pc = pc;

  stats->ring_head = (stats->ring_head + 1U) % PROF_TRACE_RING_CAP;
  if (stats->ring_count < PROF_TRACE_RING_CAP) {
    stats->ring_count++;
  }
}

