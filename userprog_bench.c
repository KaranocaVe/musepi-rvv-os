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

