#include "os.h"
#include "user_api.h"

#define HPC_MAX_WORKERS 8
#define HPC_WORKER_POLL_DELAY 8
#define HPC_POLL_YIELD_PERIOD 256U
#define HPC_SHORT_SPIN_ROUNDS 64U

struct hpc_worker_slot {
  volatile uint32_t generation;
  volatile uint32_t done_generation;
  volatile uint32_t ready;
  volatile int range_begin;
  volatile int range_end;
};

struct hpc_runtime_state {
  volatile uint32_t initialized;
  volatile uint32_t active_generation;
  volatile uint32_t active_workers;
  volatile uint32_t completed_workers;
  volatile uint32_t ready_workers;
  volatile uint32_t worker_limit;
  volatile uint32_t shutdown;
  volatile uint32_t started_workers;
  volatile uint32_t running_workers;
  volatile hpc_parallel_kernel_t kernel;
  volatile void *arg;
  struct hpc_worker_slot slots[HPC_MAX_WORKERS];
};

static struct hpc_runtime_state g_hpc_runtime;

static void hpc_zero(void *ptr, size_t size) {
  uint8_t *bytes = (uint8_t *)ptr;

  for (size_t i = 0; i < size; i++) {
    bytes[i] = 0;
  }
}

static void hpc_cpu_relax(int count) {
  while (count-- > 0) {
    asm volatile("nop");
  }
}

static int hpc_wait_for_change(volatile uint32_t *addr, uint32_t expected) {
  uint32_t spins = 0U;

  if (addr == NULL) {
    return -1;
  }

  while (*addr == expected) {
    if (spins < HPC_SHORT_SPIN_ROUNDS) {
      hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
      spins++;
      continue;
    }
    if (wait_u32(addr, expected) != 0) {
      return -1;
    }
    spins = 0U;
  }

  return 0;
}

static void hpc_store_fence(void) {
  __sync_synchronize();
}

static int hpc_min_int(int lhs, int rhs) {
  return lhs < rhs ? lhs : rhs;
}

static int hpc_clamp_workers(void) {
  int workers = HPC_MAX_WORKERS;

  if ((int)PLATFORM_ACTIVE_HARTS < workers) {
    workers = (int)PLATFORM_ACTIVE_HARTS;
  }

  if (workers < 1) {
    workers = 1;
  }

  return workers;
}

void hpc_runtime_reset(void) {
  hpc_zero(&g_hpc_runtime, sizeof(g_hpc_runtime));
}

void hpc_runtime_request_shutdown(void) {
  g_hpc_runtime.shutdown = 1U;
  for (int worker = 0; worker < HPC_MAX_WORKERS; worker++) {
    uint32_t generation = g_hpc_runtime.slots[worker].generation + 1U;

    g_hpc_runtime.slots[worker].done_generation = generation;
    g_hpc_runtime.slots[worker].generation = generation;
    (void)wake_u32(&g_hpc_runtime.slots[worker].generation, 1);
  }
  hpc_store_fence();
}

int hpc_runtime_worker_count(void) {
  int worker_count = (int)g_hpc_runtime.worker_limit;

  if (worker_count <= 0) {
    worker_count = hpc_clamp_workers();
  }

  return worker_count;
}

int hpc_runtime_set_worker_count(int worker_count) {
  if (worker_count < 1 || worker_count > hpc_clamp_workers()) {
    return -1;
  }

  g_hpc_runtime.worker_limit = (uint32_t)worker_count;
  return 0;
}

int hpc_runtime_wait_until_ready(void) {
  uint32_t want = g_hpc_runtime.worker_limit;

  if (want == 0U) {
    want = (uint32_t)hpc_clamp_workers();
    g_hpc_runtime.worker_limit = want;
  }

  while (g_hpc_runtime.ready_workers < want && g_hpc_runtime.shutdown == 0U) {
    uint32_t ready = g_hpc_runtime.ready_workers;

    if (hpc_wait_for_change(&g_hpc_runtime.ready_workers, ready) != 0) {
      return -1;
    }
  }

  return g_hpc_runtime.ready_workers >= want ? 0 : -1;
}

int hpc_runtime_wait_until_stopped(void) {
  while (g_hpc_runtime.started_workers != 0U &&
         g_hpc_runtime.running_workers != 0U) {
    uint32_t running = g_hpc_runtime.running_workers;

    if (hpc_wait_for_change(&g_hpc_runtime.running_workers, running) != 0) {
      return -1;
    }
  }
  return 0;
}

static void hpc_run_chunk_inline(int worker_id) {
  hpc_parallel_kernel_t kernel;
  void *arg;
  int begin;
  int end;
  uint32_t generation;

  if (worker_id < 0 || worker_id >= HPC_MAX_WORKERS) {
    return;
  }

  generation = g_hpc_runtime.slots[worker_id].generation;
  hpc_store_fence();
  kernel = (hpc_parallel_kernel_t)g_hpc_runtime.kernel;
  arg = (void *)g_hpc_runtime.arg;

  begin = g_hpc_runtime.slots[worker_id].range_begin;
  end = g_hpc_runtime.slots[worker_id].range_end;
  if (kernel != NULL && begin < end) {
    kernel(worker_id, begin, end, arg);
  }
  hpc_store_fence();
  g_hpc_runtime.slots[worker_id].done_generation = generation;
  __sync_fetch_and_add(&g_hpc_runtime.completed_workers, 1U);
  (void)wake_u32(&g_hpc_runtime.completed_workers, 1);
}

int hpc_parallel_for(int begin, int end, int grain,
                     hpc_parallel_kernel_t kernel, void *arg) {
  int active_worker_ids[HPC_MAX_WORKERS];
  int chunk_count;
  int worker_count;
  int target_workers;
  int dispatch_workers = 0;
  uint32_t generation;

  if (kernel == NULL || grain <= 0 || end <= begin) {
    return -1;
  }

  if (g_hpc_runtime.initialized == 0U) {
    g_hpc_runtime.initialized = 1U;
    g_hpc_runtime.worker_limit = (uint32_t)hpc_clamp_workers();
  }

  worker_count = (int)g_hpc_runtime.worker_limit;
  if (worker_count <= 0) {
    worker_count = hpc_clamp_workers();
    g_hpc_runtime.worker_limit = (uint32_t)worker_count;
  }
  chunk_count = (end - begin + grain - 1) / grain;
  target_workers = hpc_min_int(worker_count, chunk_count);
  if (target_workers < 1) {
    target_workers = 1;
  }

  generation = g_hpc_runtime.active_generation + 1U;
  g_hpc_runtime.active_generation = generation;
  g_hpc_runtime.completed_workers = 0U;
  g_hpc_runtime.active_workers = 0U;
  g_hpc_runtime.kernel = kernel;
  g_hpc_runtime.arg = arg;
  hpc_store_fence();
  for (int worker = 0;
       worker < worker_count && dispatch_workers < target_workers; worker++) {
    if (g_hpc_runtime.slots[worker].ready != 0U) {
      active_worker_ids[dispatch_workers] = worker;
      dispatch_workers++;
    }
  }
  g_hpc_runtime.active_workers = (uint32_t)dispatch_workers;
  hpc_store_fence();

  for (int rank = 0; rank < dispatch_workers; rank++) {
    int worker = active_worker_ids[rank];
    int chunk_begin = (chunk_count * rank) / dispatch_workers;
    int chunk_end = (chunk_count * (rank + 1)) / dispatch_workers;
    int worker_begin = begin + chunk_begin * grain;
    int worker_end = begin + chunk_end * grain;

    if (worker_begin > end) {
      worker_begin = end;
    }
    if (worker_end > end) {
      worker_end = end;
    }
    g_hpc_runtime.slots[worker].range_begin = worker_begin;
    g_hpc_runtime.slots[worker].range_end = worker_end;
    g_hpc_runtime.slots[worker].done_generation = 0U;
    hpc_store_fence();
    g_hpc_runtime.slots[worker].generation = generation;
    (void)wake_u32(&g_hpc_runtime.slots[worker].generation, 1);
  }

  if (dispatch_workers == 0) {
    g_hpc_runtime.active_workers = 1U;
    g_hpc_runtime.slots[0].range_begin = begin;
    g_hpc_runtime.slots[0].range_end = end;
    g_hpc_runtime.slots[0].done_generation = 0U;
    g_hpc_runtime.slots[0].generation = generation;
    hpc_store_fence();
    hpc_run_chunk_inline(0);
  }

  while (g_hpc_runtime.completed_workers < g_hpc_runtime.active_workers) {
    uint32_t completed = g_hpc_runtime.completed_workers;

    if (completed >= g_hpc_runtime.active_workers) {
      break;
    }
    if (hpc_wait_for_change(&g_hpc_runtime.completed_workers, completed) != 0) {
      return -1;
    }
  }

  hpc_store_fence();
  g_hpc_runtime.kernel = NULL;
  g_hpc_runtime.arg = NULL;

  return 0;
}

int hpc_barrier(void) {
  while (g_hpc_runtime.completed_workers < g_hpc_runtime.active_workers) {
    uint32_t completed = g_hpc_runtime.completed_workers;

    if (completed >= g_hpc_runtime.active_workers) {
      break;
    }
    if (hpc_wait_for_change(&g_hpc_runtime.completed_workers, completed) != 0) {
      return -1;
    }
  }

  return 0;
}

int hpc_reduce_sum_i32(const int *partials, int partial_count, int *result) {
  int sum = 0;

  if (partials == NULL || result == NULL || partial_count < 0) {
    return -1;
  }

  for (int i = 0; i < partial_count; i++) {
    sum += partials[i];
  }

  *result = sum;
  return 0;
}

void hpc_worker_loop(int worker_id) {
  uint32_t seen_generation = 0U;

  if (worker_id < 0 || worker_id >= HPC_MAX_WORKERS) {
    return;
  }

  if (g_hpc_runtime.initialized == 0U) {
    g_hpc_runtime.initialized = 1U;
    if (g_hpc_runtime.worker_limit == 0U) {
      g_hpc_runtime.worker_limit = (uint32_t)hpc_clamp_workers();
    }
  }

  __sync_fetch_and_add(&g_hpc_runtime.started_workers, 1U);
  __sync_fetch_and_add(&g_hpc_runtime.running_workers, 1U);
  g_hpc_runtime.slots[worker_id].ready = 1U;
  __sync_fetch_and_add(&g_hpc_runtime.ready_workers, 1U);
  (void)wake_u32(&g_hpc_runtime.ready_workers, 1);
  while (g_hpc_runtime.shutdown == 0U) {
    uint32_t generation = g_hpc_runtime.slots[worker_id].generation;

    if (generation != 0U && generation != seen_generation) {
      hpc_store_fence();
      seen_generation = generation;
      if (g_hpc_runtime.slots[worker_id].done_generation != generation) {
        hpc_run_chunk_inline(worker_id);
      }
      continue;
    }

    if (hpc_wait_for_change(&g_hpc_runtime.slots[worker_id].generation,
                            generation) != 0) {
      break;
    }
  }

  g_hpc_runtime.slots[worker_id].ready = 0U;
  __sync_fetch_and_sub(&g_hpc_runtime.running_workers, 1U);
  (void)wake_u32(&g_hpc_runtime.running_workers, 1);
  proc_exit(0);
}
