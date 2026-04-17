#include "os.h"

/*
 * UART 控制寄存器是 MMIO，基地址位于 UART0。
 */
#define UART_REG(reg) ((volatile uint8_t *)(UART0 + (reg)))

/*
 * 16550 UART 寄存器映射。
 * 同一个偏移地址在读/写模式下可能代表不同寄存器。
 */
#define RHR 0 /* 接收保持寄存器（读） */
#define THR 0 /* 发送保持寄存器（写） */
#define DLL 0 /* 波特率分频低字节（写） */
#define IER 1 /* 中断使能寄存器（写） */
#define DLM 1 /* 波特率分频高字节（写） */
#define FCR 2 /* FIFO 控制寄存器（写） */
#define ISR 2 /* 中断状态寄存器（读） */
#define LCR 3 /* 线路控制寄存器 */
#define MCR 4 /* 调制解调器控制寄存器 */
#define LSR 5 /* 线路状态寄存器 */
#define MSR 6 /* 调制解调器状态寄存器 */
#define SPR 7 /* 暂存寄存器 */

/*
 * LSR 的关键状态位：
 * - bit 0：接收区是否有数据
 * - bit 5：发送寄存器是否空闲，可继续写入
 */
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE (1 << 5)

#define uart_read_reg(reg) (*(UART_REG(reg)))
#define uart_write_reg(reg, value) (*(UART_REG(reg)) = (value))

#define UART_RX_BUFFER_SIZE 128U
#define CONSOLE_NO_OWNER ((reg_t)(~(reg_t)0U))

static volatile uint32_t g_rx_head = 0;
static volatile uint32_t g_rx_tail = 0;
static char g_rx_buffer[UART_RX_BUFFER_SIZE];
static struct spinlock g_console_lock;
static reg_t g_console_owner = CONSOLE_NO_OWNER;
static uint32_t g_console_depth = 0;
static uint32_t g_console_ready = 0;

static inline uint32_t rx_next_index(uint32_t index) {
  index++;
  if (index == UART_RX_BUFFER_SIZE) {
    index = 0;
  }
  return index;
}

static int uart_hw_try_getc(void) {
  if ((uart_read_reg(LSR) & LSR_RX_READY) == 0) {
    return -1;
  }
  return uart_read_reg(RHR);
}

static inline int console_is_ready(void) { return g_console_ready != 0U; }

static inline int console_owned_by_current_hart(void) {
  return g_console_owner == r_mhartid() && g_console_depth != 0U;
}

static void uart_rx_push(char ch) {
  uint32_t head = g_rx_head;
  uint32_t next = rx_next_index(head);

  if (next == g_rx_tail) {
    return;
  }

  g_rx_buffer[head] = ch;
  g_rx_head = next;
}

void uart_init(void) {
  uint8_t line_control;

  /* 先关闭 UART 中断。 */
  uart_write_reg(IER, 0x00);

  /*
   * 配置波特率分频寄存器。
   * 在 QEMU virt 下这部分更多是演示用途，但流程与真实 16550 一致。
   */
  line_control = uart_read_reg(LCR);
  uart_write_reg(LCR, line_control | (1 << 7));
  uart_write_reg(DLL, 0x03);
  uart_write_reg(DLM, 0x00);

  /*
   * 配置串口格式：
   * - 8 位数据位
   * - 1 位停止位
   * - 无校验
   * - 关闭分频寄存器访问
   */
  line_control = 0;
  uart_write_reg(LCR, line_control | (3 << 0));

  g_rx_head = 0;
  g_rx_tail = 0;

  /* 打开 UART 接收中断，后续字符经 PLIC + trap 路径进入内核。 */
  uart_write_reg(IER, uart_read_reg(IER) | (1 << 0));
}

void console_init(void) {
  spinlock_init(&g_console_lock);
  g_console_owner = CONSOLE_NO_OWNER;
  g_console_depth = 0U;
  g_console_ready = 1U;
}

void console_acquire(void) {
  if (!console_is_ready()) {
    return;
  }

  if (console_owned_by_current_hart()) {
    g_console_depth++;
    return;
  }

  spin_lock(&g_console_lock);
  g_console_owner = r_mhartid();
  g_console_depth = 1U;
}

void console_release(void) {
  if (!console_is_ready()) {
    return;
  }

  if (!console_owned_by_current_hart()) {
    panic("console_release owner");
  }

  g_console_depth--;
  if (g_console_depth == 0U) {
    g_console_owner = CONSOLE_NO_OWNER;
    spin_unlock(&g_console_lock);
  }
}

int uart_putc_raw(char ch) {
  while ((uart_read_reg(LSR) & LSR_TX_IDLE) == 0) {
  }
  return uart_write_reg(THR, ch);
}

void uart_puts_raw(const char *s) {
  while (*s) {
    uart_putc_raw(*s++);
  }
}

int uart_putc(char ch) {
  console_acquire();
  uart_putc_raw(ch);
  console_release();
  return 0;
}

void uart_puts(const char *s) {
  console_acquire();
  uart_puts_raw(s);
  console_release();
}

int uart_getc(void) {
  uint32_t tail = g_rx_tail;
  char ch;

  if (tail == g_rx_head) {
    return -1;
  }

  ch = g_rx_buffer[tail];
  g_rx_tail = rx_next_index(tail);
  return (unsigned char)ch;
}

void uart_isr(void) {
  int ch;

  while ((ch = uart_hw_try_getc()) >= 0) {
    char normalized = (char)ch;

    if (normalized == '\r') {
      normalized = '\n';
    }

    uart_rx_push(normalized);
  }
}
