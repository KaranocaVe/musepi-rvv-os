#include "os.h"
#include "user_api.h"

#define HPC_STENCIL_LENGTH 4096
#define HPC_MATVEC_ROWS 256
#define RVV_TEST_VECTOR_LANES 4U

struct hpc_vecadd_job {
  int *dst;
  const int *lhs;
  const int *rhs;
};

struct hpc_saxpy_job {
  int *dst;
  const int *x;
  const int *y;
  int alpha;
};

struct hpc_stencil_job {
  int *dst;
  const int *src;
};

struct hpc_dot_job {
  const int *lhs;
  const int *rhs;
  int *partials;
};

struct hpc_matvec_job {
  int *dst;
  const int *matrix;
  const int *vec;
  int cols;
};

#ifdef CONFIG_RVV
void vecadd_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  struct hpc_vecadd_job *job = (struct hpc_vecadd_job *)arg;
  int index = begin;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  while (index < end) {
    size_t vl;

    asm volatile("vsetvli %0, %4, e32, m1, ta, ma\n"
                 "vle32.v v0, (%1)\n"
                 "vle32.v v1, (%2)\n"
                 "vadd.vv v2, v0, v1\n"
                 "vse32.v v2, (%3)\n"
                 : "=&r"(vl)
                 : "r"(job->lhs + index), "r"(job->rhs + index),
                   "r"(job->dst + index), "r"((size_t)(end - index))
                 : "memory");
    index += (int)vl;
  }
}

void saxpy_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  struct hpc_saxpy_job *job = (struct hpc_saxpy_job *)arg;
  int index = begin;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  while (index < end) {
    reg_t alpha = (reg_t)job->alpha;
    size_t vl;

    asm volatile("vsetvli %0, %5, e32, m1, ta, ma\n"
                 "vle32.v v0, (%1)\n"
                 "vle32.v v1, (%2)\n"
                 "vmul.vx v2, v0, %4\n"
                 "vadd.vv v3, v2, v1\n"
                 "vse32.v v3, (%3)\n"
                 : "=&r"(vl)
                 : "r"(job->x + index), "r"(job->y + index),
                   "r"(job->dst + index), "r"(alpha), "r"((size_t)(end - index))
                 : "memory");
    index += (int)vl;
  }
}

void stencil_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  struct hpc_stencil_job *job = (struct hpc_stencil_job *)arg;
  int index = begin;
  int limit = end;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  if (index == 0) {
    job->dst[0] = job->src[0];
    index = 1;
  }
  if (limit == HPC_STENCIL_LENGTH) {
    job->dst[HPC_STENCIL_LENGTH - 1] = job->src[HPC_STENCIL_LENGTH - 1];
    limit = HPC_STENCIL_LENGTH - 1;
  }

  while (index < limit) {
    size_t vl;

    asm volatile("vsetvli %0, %4, e32, m1, ta, ma\n"
                 "vle32.v v0, (%1)\n"
                 "vle32.v v1, (%2)\n"
                 "vle32.v v2, (%3)\n"
                 "vadd.vv v3, v0, v1\n"
                 "vadd.vv v4, v3, v2\n"
                 "vse32.v v4, (%5)\n"
                 : "=&r"(vl)
                 : "r"(job->src + index - 1), "r"(job->src + index),
                   "r"(job->src + index + 1), "r"((size_t)(limit - index)),
                   "r"(job->dst + index)
                 : "memory");
    index += (int)vl;
  }
}

int dot_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  struct hpc_dot_job *job = (struct hpc_dot_job *)arg;
  int index = begin;
  int sum = 0;

  (void)worker_id;
  if (job == NULL) {
    return 0;
  }

  while (index < end) {
    size_t vl;
    int partial = 0;

    asm volatile("vsetvli %0, %4, e32, m1, ta, ma\n"
                 "vle32.v v0, (%2)\n"
                 "vle32.v v1, (%3)\n"
                 "vmul.vv v2, v0, v1\n"
                 "vmv.v.i v3, 0\n"
                 "vredsum.vs v3, v2, v3\n"
                 "vmv.x.s %1, v3\n"
                 : "=&r"(vl), "=&r"(partial)
                 : "r"(job->lhs + index), "r"(job->rhs + index),
                   "r"((size_t)(end - index))
                 : "memory");
    sum += partial;
    index += (int)vl;
  }

  return sum;
}

void matvec_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  struct hpc_matvec_job *job = (struct hpc_matvec_job *)arg;

  (void)worker_id;
  if (job == NULL) {
    return;
  }

  for (int row = begin; row < end; row++) {
    const int *row_ptr = job->matrix + row * job->cols;
    int index = 0;
    int sum = 0;

    while (index < job->cols) {
      size_t vl;
      int partial = 0;

      asm volatile("vsetvli %0, %4, e32, m1, ta, ma\n"
                   "vle32.v v0, (%2)\n"
                   "vle32.v v1, (%3)\n"
                   "vmul.vv v2, v0, v1\n"
                   "vmv.v.i v3, 0\n"
                   "vredsum.vs v3, v2, v3\n"
                   "vmv.x.s %1, v3\n"
                   : "=&r"(vl), "=&r"(partial)
                   : "r"(row_ptr + index), "r"(job->vec + index),
                     "r"((size_t)(job->cols - index))
                   : "memory");
      sum += partial;
      index += (int)vl;
    }

    job->dst[row] = sum;
  }
}

reg_t rvv_probe_expected_lane1(int fill_value) {
  return (reg_t)(fill_value + 17);
}

reg_t rvv_probe_expected_lane2(int fill_value) {
  return (reg_t)(fill_value + 29);
}

reg_t rvv_probe_expected_lane3(int fill_value) {
  return (reg_t)(fill_value + 43);
}

void rvv_probe_seed_registers(int fill_value) {
  reg_t vl = 0;
  reg_t fill0 = (reg_t)fill_value;
  reg_t fill1 = rvv_probe_expected_lane1(fill_value);
  reg_t fill2 = rvv_probe_expected_lane2(fill_value);
  reg_t fill3 = rvv_probe_expected_lane3(fill_value);

  asm volatile("vsetivli %0, 4, e32, m1, ta, ma\n"
               "vmv.v.x v0, %1\n"
               "vmv.v.x v8, %2\n"
               "vmv.v.x v16, %3\n"
               "vmv.v.x v24, %4\n"
               "vadd.vi v0, v0, 1\n"
               "vadd.vi v8, v8, 1\n"
               "vadd.vi v16, v16, 1\n"
               "vadd.vi v24, v24, 1\n"
               "vadd.vi v0, v0, -1\n"
               "vadd.vi v8, v8, -1\n"
               "vadd.vi v16, v16, -1\n"
               "vadd.vi v24, v24, -1\n"
               : "=&r"(vl)
               : "r"(fill0), "r"(fill1), "r"(fill2), "r"(fill3)
               : "memory");

  (void)vl;
}

int rvv_probe_validate_registers(int fill_value) {
  reg_t vl = 0;
  reg_t lane0 = 0;
  reg_t lane1 = 0;
  reg_t lane2 = 0;
  reg_t lane3 = 0;

  asm volatile("vsetivli %0, 4, e32, m1, ta, ma\n"
               "vmv.x.s %1, v0\n"
               "vmv.x.s %2, v8\n"
               "vmv.x.s %3, v16\n"
               "vmv.x.s %4, v24\n"
               : "=&r"(vl), "=&r"(lane0), "=&r"(lane1), "=&r"(lane2),
                 "=&r"(lane3)
               :
               : "memory");

  if (vl != RVV_TEST_VECTOR_LANES) {
    return -1;
  }

  if ((int)lane0 != fill_value ||
      lane1 != rvv_probe_expected_lane1(fill_value) ||
      lane2 != rvv_probe_expected_lane2(fill_value) ||
      lane3 != rvv_probe_expected_lane3(fill_value)) {
    return -1;
  }

  return 0;
}
#else
void vecadd_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  (void)worker_id;
  (void)begin;
  (void)end;
  (void)arg;
}

void saxpy_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  (void)worker_id;
  (void)begin;
  (void)end;
  (void)arg;
}

void stencil_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  (void)worker_id;
  (void)begin;
  (void)end;
  (void)arg;
}

int dot_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  (void)worker_id;
  (void)begin;
  (void)end;
  (void)arg;
  return 0;
}

void matvec_rvv_kernel_range(int worker_id, int begin, int end, void *arg) {
  (void)worker_id;
  (void)begin;
  (void)end;
  (void)arg;
}

reg_t rvv_probe_expected_lane1(int fill_value) {
  return (reg_t)fill_value;
}
reg_t rvv_probe_expected_lane2(int fill_value) {
  return (reg_t)fill_value;
}
reg_t rvv_probe_expected_lane3(int fill_value) {
  return (reg_t)fill_value;
}
void rvv_probe_seed_registers(int fill_value) {
  (void)fill_value;
}
int rvv_probe_validate_registers(int fill_value) {
  (void)fill_value;
  return -1;
}
#endif
