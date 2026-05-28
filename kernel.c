#include "os.h"

// 这些初始化函数只在内核启动阶段调用一次，因此只在当前文件中显式声明。
extern void uart_init(void);
extern void page_init(void);
extern void os_main(void);
extern void _start(void);

static volatile reg_t g_boot_hart = (reg_t)(~(reg_t)0U);
volatile uint32_t g_boot_claim __attribute__((section(".data"))) = 0U;
volatile uint32_t g_boot_release_flag __attribute__((section(".data"))) = 0U;

reg_t boot_hartid(void) {
  return g_boot_hart;
}

#ifdef CONFIG_RVV
static void rvv_smoke_test(void) {
  reg_t vl = 0;
  reg_t lane0 = 0;
  reg_t vlenb = r_vlenb();

  if (g_rvv_vlenb == 0U || g_rvv_context_bytes == 0U) {
    panic("rvv runtime metadata missing");
  }
  if (vlenb != g_rvv_vlenb) {
    panic("rvv smoke vlenb mismatch");
  }

  asm volatile("vsetivli %0, 4, e32, m1, ta, ma\n"
               "vmv.v.i v0, 7\n"
               "vmv.x.s %1, v0\n"
               : "=r"(vl), "=r"(lane0)
               :
               : "memory");

  if (vl != 4 || lane0 != 7) {
    panic("rvv smoke test failed");
  }

  kprintf("rvv smoke test: ok (vl=%d, lane0=%d, vlenb=%d)\n", (int)vl,
          (int)lane0, (int)vlenb);
}
#endif

// 通过 SBI HSM 启动参与实验的次级 hart。
static void boot_secondary_harts(void) {
  reg_t boot_hart = boot_hartid();

  for (uint32_t hart = 0; hart < PLATFORM_ACTIVE_HARTS; hart++) {
    if ((reg_t)hart == boot_hart) {
      continue;
    }

    struct sbiret ret =
        sbi_hart_start((uint64_t)hart, (uint64_t)(reg_t)_start,
                       (uint64_t)PLATFORM_SECONDARY_HART_OPAQUE);
    if (ret.error != 0) {
      kprintf("hart_start failed: hart=%d error=%d\n", (int)hart,
              (int)ret.error);
    }
  }
}

// 次级 hart 的启动入口，完成本地陷入、调度和定时器初始化后进入调度器。
void secondary_hart_main(reg_t opaque) {
  reg_t hart = r_tp();
  (void)opaque;
  trap_init();
  prof_init_hart();
  sched_init_hart();
  timer_init();
  plic_init();
  kprintf("secondary hart online hart=%d\n", (int)hart);
  prof_note_sched_reason(1U);
  schedule();
}

// 主 hart 的内核入口，完成全局初始化、创建任务并启动多 hart 调度。
void start_kernel(reg_t opaque) {
  (void)opaque;

  reg_t hart = r_tp();
  g_boot_hart = hart;
  __sync_synchronize();

  uart_init();
  console_init();
  uart_puts("Hello, World!\n");

  page_init();
  trap_init();
#ifdef CONFIG_RVV
  sched_rvv_init();
#endif
  prof_init();
  prof_init_hart();
  sched_init();
  timer_init();
  plic_init();

#ifdef CONFIG_RVV
  rvv_smoke_test();
#endif

  os_main();

  __sync_synchronize();
  g_boot_release_flag = 1U;
  __sync_synchronize();
  boot_secondary_harts();

  sched_start();
  prof_note_sched_reason(1U);
  schedule();

  uart_puts("Would not go here!\n");
  while (1) {
  }; // 停在这里，方便调试。
}
