#include "user_api.h"

#define BENCH_HELPER_CHILDREN 2
#define BENCH_HELPER_LOOPS_A "96"
#define BENCH_HELPER_LOOPS_B "128"
#define BENCH_WORK_ROUNDS 8
#define BENCH_VECADD_LENGTH 2048
#define BENCH_SAXPY_LENGTH 2048
#define BENCH_STENCIL_LENGTH 2048
#define BENCH_DOT_LENGTH 2048
#define BENCH_MATVEC_ROWS 96
#define BENCH_MATVEC_COLS 128
#define BENCH_PROGRESS_YIELDS 16
#define BENCH_FILE_PATH "/bench.tmp"
#define BENCH_FILE_PAYLOAD "bench memfs payload"

static int g_vecadd_lhs[BENCH_VECADD_LENGTH];
static int g_vecadd_rhs[BENCH_VECADD_LENGTH];
static int g_vecadd_out[BENCH_VECADD_LENGTH];
static int g_saxpy_x[BENCH_SAXPY_LENGTH];
static int g_saxpy_y[BENCH_SAXPY_LENGTH];
static int g_saxpy_out[BENCH_SAXPY_LENGTH];
static int g_stencil_src[BENCH_STENCIL_LENGTH];
static int g_stencil_out[BENCH_STENCIL_LENGTH];
static int g_dot_lhs[BENCH_DOT_LENGTH];
static int g_dot_rhs[BENCH_DOT_LENGTH];
static int g_matvec_matrix[BENCH_MATVEC_ROWS * BENCH_MATVEC_COLS];
static int g_matvec_vec[BENCH_MATVEC_COLS];
static int g_matvec_out[BENCH_MATVEC_ROWS];

static int str_eq_local(const char *lhs, const char *rhs) {
  int i = 0;

  if (lhs == NULL || rhs == NULL) {
    return 0;
  }
  while (lhs[i] != '\0' && rhs[i] != '\0') {
    if (lhs[i] != rhs[i]) {
      return 0;
    }
    i++;
  }
  return lhs[i] == rhs[i];
}

static uint64_t bench_checksum_i32(const int *data, int length) {
  uint64_t checksum = 0U;

  if (data == NULL || length <= 0) {
    return 0U;
  }

  for (int i = 0; i < length; i++) {
    checksum = checksum * 131U + (uint32_t)(data[i] + 32768);
  }
  return checksum;
}

static void bench_prepare_inputs(void) {
  for (int i = 0; i < BENCH_VECADD_LENGTH; i++) {
    g_vecadd_lhs[i] = (i * 3) % 257;
    g_vecadd_rhs[i] = ((i * 5) + 11) % 251;
    g_vecadd_out[i] = 0;
  }
  for (int i = 0; i < BENCH_SAXPY_LENGTH; i++) {
    g_saxpy_x[i] = (i % 31) - 15;
    g_saxpy_y[i] = (i % 19) + 7;
    g_saxpy_out[i] = 0;
  }
  for (int i = 0; i < BENCH_STENCIL_LENGTH; i++) {
    g_stencil_src[i] = (i * 7) % 101;
    g_stencil_out[i] = 0;
  }
  for (int i = 0; i < BENCH_DOT_LENGTH; i++) {
    g_dot_lhs[i] = (i % 23) - 11;
    g_dot_rhs[i] = (i % 17) + 3;
  }
  for (int col = 0; col < BENCH_MATVEC_COLS; col++) {
    g_matvec_vec[col] = (col % 13) + 1;
  }
  for (int row = 0; row < BENCH_MATVEC_ROWS; row++) {
    g_matvec_out[row] = 0;
    for (int col = 0; col < BENCH_MATVEC_COLS; col++) {
      g_matvec_matrix[row * BENCH_MATVEC_COLS + col] = ((row * 9) + col * 5) % 29;
    }
  }
}

static uint64_t bench_run_workload(void) {
  uint64_t checksum = 0U;
  int dot = 0;

  for (int round = 0; round < BENCH_WORK_ROUNDS; round++) {
    for (int i = 0; i < BENCH_VECADD_LENGTH; i++) {
      g_vecadd_out[i] = g_vecadd_lhs[i] + g_vecadd_rhs[i] + round;
    }
    checksum += bench_checksum_i32(g_vecadd_out, BENCH_VECADD_LENGTH);

    for (int i = 0; i < BENCH_SAXPY_LENGTH; i++) {
      g_saxpy_out[i] = 7 * g_saxpy_x[i] + g_saxpy_y[i] + round;
    }
    checksum += bench_checksum_i32(g_saxpy_out, BENCH_SAXPY_LENGTH);

    g_stencil_out[0] = g_stencil_src[0];
    for (int i = 1; i < BENCH_STENCIL_LENGTH - 1; i++) {
      g_stencil_out[i] =
          g_stencil_src[i - 1] + g_stencil_src[i] + g_stencil_src[i + 1] + round;
    }
    g_stencil_out[BENCH_STENCIL_LENGTH - 1] =
        g_stencil_src[BENCH_STENCIL_LENGTH - 1];
    checksum += bench_checksum_i32(g_stencil_out, BENCH_STENCIL_LENGTH);

    dot = 0;
    for (int i = 0; i < BENCH_DOT_LENGTH; i++) {
      dot += g_dot_lhs[i] * g_dot_rhs[i];
    }
    checksum += (uint64_t)(uint32_t)(dot + 32768);

    for (int row = 0; row < BENCH_MATVEC_ROWS; row++) {
      int sum = 0;

      for (int col = 0; col < BENCH_MATVEC_COLS; col++) {
        sum += g_matvec_matrix[row * BENCH_MATVEC_COLS + col] * g_matvec_vec[col];
      }
      g_matvec_out[row] = sum + round;
    }
    checksum += bench_checksum_i32(g_matvec_out, BENCH_MATVEC_ROWS);
    user_program_runtime_yield();
  }

  return checksum;
}

static int bench_memfs_roundtrip(void) {
  static const char payload[] = BENCH_FILE_PAYLOAD;
  char buf[sizeof(payload)];
  int fd;
  int total = 0;
  int payload_len = (int)(sizeof(payload) - 1U);

  fd = open(BENCH_FILE_PATH, O_CREATE | O_TRUNC | O_RDWR);
  if (fd < 0) {
    return -1;
  }
  if (write(fd, payload, (unsigned int)payload_len) != payload_len) {
    (void)close(fd);
    (void)unlink(BENCH_FILE_PATH);
    return -1;
  }
  if (lseek(fd, 0, SEEK_SET) < 0) {
    (void)close(fd);
    (void)unlink(BENCH_FILE_PATH);
    return -1;
  }
  while (total < payload_len) {
    int n = read(fd, &buf[total], (unsigned int)(payload_len - total));

    if (n <= 0) {
      (void)close(fd);
      (void)unlink(BENCH_FILE_PATH);
      return -1;
    }
    total += n;
  }
  buf[payload_len] = '\0';
  (void)close(fd);
  (void)unlink(BENCH_FILE_PATH);
  return str_eq_local(buf, payload) ? 0 : -1;
}

static void bench_cleanup_children(int child_pids[], int child_count) {
  int status = 0;

  for (int i = 0; i < child_count; i++) {
    if (child_pids[i] > 0) {
      (void)kill(child_pids[i]);
    }
  }
  for (int i = 0; i < child_count; i++) {
    if (child_pids[i] > 0) {
      (void)waitpid(child_pids[i], &status);
      child_pids[i] = -1;
    }
  }
}

void user_program_main(void) {
  static const char *const helper_argvs[BENCH_HELPER_CHILDREN] = {
      BENCH_HELPER_LOOPS_A,
      BENCH_HELPER_LOOPS_B,
  };
  int child_pids[BENCH_HELPER_CHILDREN] = {-1, -1};
  int child_count = 0;
  uint64_t checksum;

  bench_prepare_inputs();
  if (stats_reset() != 0) {
    puts("bench failed");
    proc_exit(-1);
  }

  for (int i = 0; i < BENCH_HELPER_CHILDREN; i++) {
    child_pids[i] = spawn("/bin/spin", 1, &helper_argvs[i]);
    if (child_pids[i] < 0) {
      bench_cleanup_children(child_pids, child_count);
      puts("bench failed");
      proc_exit(-1);
    }
    child_count++;
  }

  for (int round = 0; round < BENCH_PROGRESS_YIELDS; round++) {
    user_program_runtime_yield();
  }

  checksum = bench_run_workload();
  if (checksum == 0U || bench_memfs_roundtrip() != 0) {
    bench_cleanup_children(child_pids, child_count);
    puts("bench failed");
    proc_exit(-1);
  }

  if (stats_dump() != 0) {
    bench_cleanup_children(child_pids, child_count);
    puts("bench failed");
    proc_exit(-1);
  }

  bench_cleanup_children(child_pids, child_count);
  printf("bench-result checksum=%ld helpers=%d result=ok\n", (long)checksum,
         child_count);
}
