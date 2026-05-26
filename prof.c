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

static uint64_t prof_read_counter_value(uint32_t mask) {
  switch (mask) {
  case PROF_PMU_BRANCH_MISSES:
    return prof_read_hpmcounter3();
  case PROF_PMU_BACKEND_STALLS:
    return prof_read_hpmcounter4();
  case PROF_PMU_DCACHE_MISSES:
    return prof_read_hpmcounter5();
  case PROF_PMU_ICACHE_MISSES:
    return prof_read_hpmcounter6();
  default:
    return 0U;
  }
}

static void prof_snapshot_local_hart_locked(int hart) {
  struct prof_hart_stats *stats;

  if (hart < 0 || hart >= MAXNUM_CPU) {
    return;
  }

  stats = &g_prof.harts[hart];
  stats->last_cycle = prof_read_cycle();
  stats->last_instret = prof_read_instret();
  if ((stats->pmu_enabled_mask & PROF_PMU_BRANCH_MISSES) != 0U) {
    stats->last_branch_misses =
        prof_read_counter_value(PROF_PMU_BRANCH_MISSES);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_BACKEND_STALLS) != 0U) {
    stats->last_backend_stalls =
        prof_read_counter_value(PROF_PMU_BACKEND_STALLS);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_DCACHE_MISSES) != 0U) {
    stats->last_dcache_misses =
        prof_read_counter_value(PROF_PMU_DCACHE_MISSES);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_ICACHE_MISSES) != 0U) {
    stats->last_icache_misses =
        prof_read_counter_value(PROF_PMU_ICACHE_MISSES);
  }
  stats->baseline_pending = 0U;
}

static void prof_reset_hart_locked(int hart) {
  uint32_t pmu_enabled_mask;

  if (hart < 0 || hart >= MAXNUM_CPU) {
    return;
  }

  pmu_enabled_mask = g_prof.harts[hart].pmu_enabled_mask;
  util_zero(&g_prof.harts[hart], sizeof(g_prof.harts[hart]));
  g_prof.harts[hart].pmu_enabled_mask = pmu_enabled_mask;
  g_prof.harts[hart].baseline_pending = 1U;
}

#ifdef CONFIG_PLATFORM_K1
static int prof_try_enable_counter(unsigned long counter_idx,
                                   uint64_t event_idx) {
  struct sbiret ret;

  ret = sbi_pmu_ctr_stop(counter_idx, 1U, SBI_PMU_STOP_FLAG_RESET);
  (void)ret;

  ret = sbi_pmu_ctr_cfg_match(counter_idx, 1U, SBI_PMU_CFG_FLAG_CLEAR_VALUE,
                              event_idx, 0U);
  if (ret.error != 0) {
    return 0;
  }

  ret = sbi_pmu_ctr_start(counter_idx, 1U, 0U, 0U);
  return ret.error == 0 ? 1 : 0;
}
#endif

static uint32_t prof_pmu_setup_hart(void) {
  uint32_t enabled = 0U;

#ifdef CONFIG_PLATFORM_K1
  if (prof_try_enable_counter(3U, sbi_pmu_event_hw(SBI_PMU_HW_BRANCH_MISSES)) !=
      0) {
    enabled |= PROF_PMU_BRANCH_MISSES;
  }
  if (prof_try_enable_counter(
          4U, sbi_pmu_event_hw(SBI_PMU_HW_STALLED_CYCLES_BACKEND)) != 0) {
    enabled |= PROF_PMU_BACKEND_STALLS;
  }
  if (prof_try_enable_counter(
          5U, sbi_pmu_event_hw_cache(SBI_PMU_HW_CACHE_L1D,
                                     SBI_PMU_HW_CACHE_OP_READ,
                                     SBI_PMU_HW_CACHE_RESULT_MISS)) != 0) {
    enabled |= PROF_PMU_DCACHE_MISSES;
  }
  if (prof_try_enable_counter(
          6U, sbi_pmu_event_hw_cache(SBI_PMU_HW_CACHE_L1I,
                                     SBI_PMU_HW_CACHE_OP_READ,
                                     SBI_PMU_HW_CACHE_RESULT_MISS)) != 0) {
    enabled |= PROF_PMU_ICACHE_MISSES;
  }
#endif

  return enabled;
}

void prof_init(void) {
  if (g_prof.initialized != 0U) {
    return;
  }

  util_zero(&g_prof, sizeof(g_prof));
  spinlock_init(&g_prof.lock);
  g_prof.initialized = 1U;
  prof_reset();
}

void prof_init_hart(void) {
  reg_t hart = r_tp();
  uint32_t pmu_enabled_mask;

  if (g_prof.initialized == 0U) {
    prof_init();
  }
  if (hart >= MAXNUM_CPU) {
    return;
  }
  pmu_enabled_mask = prof_pmu_setup_hart();
  spin_lock(&g_prof.lock);
  g_prof.harts[hart].pmu_enabled_mask = pmu_enabled_mask;
  g_prof.harts[hart].baseline_pending = 1U;
  prof_snapshot_local_hart_locked((int)hart);
  spin_unlock(&g_prof.lock);
}

void prof_reset(void) {
  reg_t current_hart = r_tp();

  spin_lock(&g_prof.lock);
  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    prof_reset_hart_locked(hart);
    g_prof.pending_sched_reason[hart] = PROF_SCHED_REASON_UNKNOWN;
  }
  if (current_hart < MAXNUM_CPU) {
    prof_snapshot_local_hart_locked((int)current_hart);
  }
  spin_unlock(&g_prof.lock);
}

void prof_note_sched_reason(uint32_t reason) {
  reg_t hart = r_tp();

  if (hart >= MAXNUM_CPU || g_prof.initialized == 0U) {
    return;
  }
  spin_lock(&g_prof.lock);
  g_prof.pending_sched_reason[hart] = reason;
  spin_unlock(&g_prof.lock);
}

void prof_note_timer_sample(reg_t pc) {
  reg_t hart = r_tp();
  uint64_t cycle_now;
  uint64_t instret_now;
  uint64_t branch_now = 0U;
  uint64_t backend_now = 0U;
  uint64_t dcache_now = 0U;
  uint64_t icache_now = 0U;
  struct prof_hart_stats *stats;

  if (hart >= MAXNUM_CPU || g_prof.initialized == 0U) {
    return;
  }

  spin_lock(&g_prof.lock);
  stats = &g_prof.harts[hart];
  cycle_now = prof_read_cycle();
  instret_now = prof_read_instret();
  if ((stats->pmu_enabled_mask & PROF_PMU_BRANCH_MISSES) != 0U) {
    branch_now = prof_read_counter_value(PROF_PMU_BRANCH_MISSES);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_BACKEND_STALLS) != 0U) {
    backend_now = prof_read_counter_value(PROF_PMU_BACKEND_STALLS);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_DCACHE_MISSES) != 0U) {
    dcache_now = prof_read_counter_value(PROF_PMU_DCACHE_MISSES);
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_ICACHE_MISSES) != 0U) {
    icache_now = prof_read_counter_value(PROF_PMU_ICACHE_MISSES);
  }
  if (stats->baseline_pending != 0U) {
    prof_snapshot_local_hart_locked((int)hart);
    prof_note_pc_sample_locked((int)hart, pc);
    spin_unlock(&g_prof.lock);
    return;
  }
  if (stats->last_cycle != 0U && cycle_now >= stats->last_cycle) {
    stats->user_cycles += cycle_now - stats->last_cycle;
  }
  if (stats->last_instret != 0U && instret_now >= stats->last_instret) {
    stats->user_instret += instret_now - stats->last_instret;
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_BRANCH_MISSES) != 0U &&
      branch_now >= stats->last_branch_misses) {
    stats->branch_misses += branch_now - stats->last_branch_misses;
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_BACKEND_STALLS) != 0U &&
      backend_now >= stats->last_backend_stalls) {
    stats->backend_stalls += backend_now - stats->last_backend_stalls;
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_DCACHE_MISSES) != 0U &&
      dcache_now >= stats->last_dcache_misses) {
    stats->dcache_misses += dcache_now - stats->last_dcache_misses;
  }
  if ((stats->pmu_enabled_mask & PROF_PMU_ICACHE_MISSES) != 0U &&
      icache_now >= stats->last_icache_misses) {
    stats->icache_misses += icache_now - stats->last_icache_misses;
  }
  stats->last_cycle = cycle_now;
  stats->last_instret = instret_now;
  stats->last_branch_misses = branch_now;
  stats->last_backend_stalls = backend_now;
  stats->last_dcache_misses = dcache_now;
  stats->last_icache_misses = icache_now;
  prof_note_pc_sample_locked((int)hart, pc);
  spin_unlock(&g_prof.lock);
}

void prof_note_schedule_event(int previous_task, int next_task, int prev_pid,
                              int next_pid, reg_t next_pc) {
  reg_t hart = r_tp();
  uint32_t reason = PROF_SCHED_REASON_UNKNOWN;

  if (hart >= MAXNUM_CPU || g_prof.initialized == 0U) {
    return;
  }

  spin_lock(&g_prof.lock);
  reason = g_prof.pending_sched_reason[hart];
  if (reason == PROF_SCHED_REASON_UNKNOWN && previous_task < 0) {
    reason = PROF_SCHED_REASON_BOOT;
  }
  g_prof.pending_sched_reason[hart] = PROF_SCHED_REASON_UNKNOWN;
  prof_append_trace_locked((int)hart, previous_task, next_task, prev_pid, next_pid,
                           reason, next_pc);
  spin_unlock(&g_prof.lock);
}

int prof_dump(int verbose_trace) {
  if (g_prof.initialized == 0U) {
    return -1;
  }

  spin_lock(&g_prof.lock);
  for (int hart = 0; hart < MAXNUM_CPU; hart++) {
    struct prof_hart_stats *stats = &g_prof.harts[hart];

    if (stats->pc_samples == 0U && stats->ring_count == 0U &&
        stats->user_cycles == 0U && stats->user_instret == 0U &&
        stats->branch_misses == 0U && stats->backend_stalls == 0U &&
        stats->icache_misses == 0U && stats->dcache_misses == 0U) {
      continue;
    }
    kprintf("prof-hart hart=%d samples=%d cycles=%ld instret=%ld branch_misses=%ld backend_stalls=%ld icache_misses=%ld dcache_misses=%ld result=ok\n",
            hart, (int)stats->pc_samples, (long)stats->user_cycles,
            (long)stats->user_instret, (long)stats->branch_misses,
            (long)stats->backend_stalls, (long)stats->icache_misses,
            (long)stats->dcache_misses);
    for (int i = 0; i < PROF_PC_SAMPLE_BUCKETS; i++) {
      if (stats->buckets[i].samples == 0U) {
        continue;
      }
      kprintf("prof-sample hart=%d samples=%d pc=0x%lx symbol=%s program=%s pid=%d sympc=0x%lx symsz=%d\n",
              hart, (int)stats->buckets[i].samples,
              (unsigned long)stats->buckets[i].pc,
              stats->buckets[i].symbol[0] != '\0' ? stats->buckets[i].symbol
                                                  : "unknown",
              stats->buckets[i].program[0] != '\0' ? stats->buckets[i].program
                                                   : "unknown",
              stats->buckets[i].pid,
              (unsigned long)stats->buckets[i].symbol_pc,
              (int)stats->buckets[i].symbol_size);
    }
    if (verbose_trace != 0) {
      uint32_t begin = (stats->ring_head + PROF_TRACE_RING_CAP - stats->ring_count) %
                       PROF_TRACE_RING_CAP;

      for (uint32_t i = 0; i < stats->ring_count; i++) {
        uint32_t slot = (begin + i) % PROF_TRACE_RING_CAP;
        struct prof_trace_event *event = &stats->ring[slot];

        kprintf("prof-trace hart=%d cycle=%ld reason=%s prev_task=%d next_task=%d prev_pid=%d next_pid=%d next_pc=0x%lx\n",
                event->hart, (long)event->cycle, prof_reason_name(event->reason),
                event->prev_task, event->next_task, event->prev_pid,
                event->next_pid, (unsigned long)event->pc);
      }
    }
  }
  spin_unlock(&g_prof.lock);
  return 0;
}
