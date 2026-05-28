#include "os.h"
#include "user_api.h"

#define HPC_MAX_WORKERS 8
#define HPC_WORKER_POLL_DELAY 8

struct hpc_worker_slot {
  volatile uint32_t generation;
  volatile uint32_t done_generation;
  volatile uint32_t ready;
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
  volatile int dispatch_next;
  volatile int dispatch_end;
  volatile int dispatch_grain;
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
    hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
  }

  return g_hpc_runtime.ready_workers >= want ? 0 : -1;
}

int hpc_runtime_wait_until_stopped(void) {
  while (g_hpc_runtime.started_workers != 0U &&
         g_hpc_runtime.running_workers != 0U) {
    hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
  }
  return 0;
}

static void hpc_run_chunk_inline(int worker_id) {
  hpc_parallel_kernel_t kernel;
  void *arg;
  uint32_t generation;

  if (worker_id < 0 || worker_id >= HPC_MAX_WORKERS) {
    return;
  }

  generation = g_hpc_runtime.slots[worker_id].generation;
  hpc_store_fence();
  kernel = (hpc_parallel_kernel_t)g_hpc_runtime.kernel;
  arg = (void *)g_hpc_runtime.arg;

  while (kernel != NULL) {
    int begin = __sync_fetch_and_add(&g_hpc_runtime.dispatch_next,
                                     g_hpc_runtime.dispatch_grain);
    int end;

    if (begin >= g_hpc_runtime.dispatch_end) {
      break;
    }

    end = hpc_min_int(begin + g_hpc_runtime.dispatch_grain,
                      g_hpc_runtime.dispatch_end);
    kernel(worker_id, begin, end, arg);
  }
  hpc_store_fence();
  g_hpc_runtime.slots[worker_id].done_generation = generation;
  __sync_fetch_and_add(&g_hpc_runtime.completed_workers, 1U);
}

int hpc_parallel_for(int begin, int end, int grain,
                     hpc_parallel_kernel_t kernel, void *arg) {
  int worker_count;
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

  generation = g_hpc_runtime.active_generation + 1U;
  g_hpc_runtime.active_generation = generation;
  g_hpc_runtime.completed_workers = 0U;
  g_hpc_runtime.active_workers = 0U;
  g_hpc_runtime.dispatch_next = begin;
  g_hpc_runtime.dispatch_end = end;
  g_hpc_runtime.dispatch_grain = grain;
  g_hpc_runtime.kernel = kernel;
  g_hpc_runtime.arg = arg;
  hpc_store_fence();
  for (int worker = 0; worker < worker_count; worker++) {
    if (g_hpc_runtime.slots[worker].ready != 0U) {
      g_hpc_runtime.slots[worker].done_generation = 0U;
      g_hpc_runtime.slots[worker].generation = generation;
      dispatch_workers++;
    }
  }
  g_hpc_runtime.active_workers = (uint32_t)dispatch_workers;
  hpc_store_fence();

  if (dispatch_workers == 0) {
    g_hpc_runtime.active_workers = 1U;
    g_hpc_runtime.slots[0].done_generation = 0U;
    g_hpc_runtime.slots[0].generation = generation;
    hpc_store_fence();
    hpc_run_chunk_inline(0);
  }

  while (g_hpc_runtime.completed_workers < g_hpc_runtime.active_workers) {
    hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
  }

  hpc_store_fence();
  g_hpc_runtime.kernel = NULL;
  g_hpc_runtime.arg = NULL;

  return 0;
}

int hpc_barrier(void) {
  while (g_hpc_runtime.completed_workers < g_hpc_runtime.active_workers) {
    hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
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

    hpc_cpu_relax(HPC_WORKER_POLL_DELAY);
  }

  g_hpc_runtime.slots[worker_id].ready = 0U;
  __sync_fetch_and_sub(&g_hpc_runtime.running_workers, 1U);
  proc_exit(0);
}
