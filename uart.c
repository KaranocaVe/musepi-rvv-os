#include "os.h"

// UART 控制寄存器是 MMIO，基地址位于 UART0。
#define UART_REG(reg) ((volatile uint8_t *)(UART0 + (reg)))

// 16550 UART 寄存器映射。同一个偏移地址在读/写模式下可能代表不同寄存器。
#define RHR 0 // 接收保持寄存器（读）
#define THR 0 // 发送保持寄存器（写）
#define DLL 0 // 波特率分频低字节（写）
#define IER 1 // 中断使能寄存器（写）
#define DLM 1 // 波特率分频高字节（写）
#define FCR 2 // FIFO 控制寄存器（写）
#define ISR 2 // 中断状态寄存器（读）
#define LCR 3 // 线路控制寄存器
#define MCR 4 // 调制解调器控制寄存器
#define LSR 5 // 线路状态寄存器
#define MSR 6 // 调制解调器状态寄存器
#define SPR 7 // 暂存寄存器

// LSR bit 0 表示接收区有数据，bit 5 表示发送寄存器空闲。
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE (1 << 5)

#define uart_read_reg(reg) (*(UART_REG(reg)))
#define uart_write_reg(reg, value) (*(UART_REG(reg)) = (value))

#define UART_RX_BUFFER_SIZE 128U
#define CONSOLE_NO_OWNER ((reg_t)(~(reg_t)0U))

static volatile uint32_t g_rx_head = 0;
static volatile uint32_t g_rx_tail = 0;
static char g_rx_buffer[UART_RX_BUFFER_SIZE];
static struct spinlock g_rx_lock;
static struct spinlock g_console_lock;
static reg_t g_console_owner = CONSOLE_NO_OWNER;
static uint32_t g_console_depth = 0;
static uint32_t g_console_ready = 0;

// 返回环形缓冲区的下一个索引。
static inline uint32_t rx_next_index(uint32_t index) {
  index++;
  if (index == UART_RX_BUFFER_SIZE) {
    index = 0;
  }
  return index;
}

// 非阻塞读取 UART 硬件 FIFO；无字符时返回 -1。
static int uart_hw_try_getc(void) {
  if ((uart_read_reg(LSR) & LSR_RX_READY) == 0) {
    return -1;
  }
  return uart_read_reg(RHR);
}

// 判断控制台锁是否已经初始化完成。
static inline int console_is_ready(void) { return g_console_ready != 0U; }

// 判断当前 hart 是否正持有可重入控制台锁。
static inline int console_owned_by_current_hart(void) {
  return g_console_owner == r_mhartid() && g_console_depth != 0U;
}

// 把字符放入 UART 接收环形缓冲；缓冲满时丢弃新字符。
static void uart_rx_push(char ch) {
  uint32_t head = g_rx_head;
  uint32_t next = rx_next_index(head);

  if (next == g_rx_tail) {
    // 缓冲区满时丢弃新字符，避免 ISR 阻塞在输入路径上。
    return;
  }

  g_rx_buffer[head] = ch;
  g_rx_head = next;
}

// 在持有 g_rx_lock 时，把硬件 FIFO 中的字符搬到软件缓冲。
static void uart_rx_drain_hardware_locked(void) {
  int ch;

  while ((ch = uart_hw_try_getc()) >= 0) {
    char normalized = (char)ch;

    if (normalized == '\r') {
      normalized = '\n';
    }

    uart_rx_push(normalized);
  }
}

// 从 UART 接收环形缓冲取出一个字符；无字符时返回 -1。
static int uart_rx_pop(void) {
  uint32_t tail = g_rx_tail;
  char ch;

  if (tail == g_rx_head) {
    return -1;
  }

  ch = g_rx_buffer[tail];
  g_rx_tail = rx_next_index(tail);
  return (unsigned char)ch;
}

// 初始化 UART 硬件和接收缓冲，打开 UART 接收中断。
void uart_init(void) {
  uint8_t line_control;

  uart_write_reg(IER, 0x00);

  // 在 QEMU virt 下波特率配置更多是演示用途，但流程与真实 16550 一致。
  line_control = uart_read_reg(LCR);
  uart_write_reg(LCR, line_control | (1 << 7));
  uart_write_reg(DLL, 0x03);
  uart_write_reg(DLM, 0x00);

  // 配置为 8 位数据位、1 位停止位、无校验，并关闭分频寄存器访问。
  line_control = 0;
  uart_write_reg(LCR, line_control | (3 << 0));

  g_rx_head = 0;
  g_rx_tail = 0;
  spinlock_init(&g_rx_lock);

  // 打开 UART 接收中断，后续字符经 PLIC + trap 路径进入内核。
  uart_write_reg(IER, uart_read_reg(IER) | (1 << 0));
}

// 初始化控制台锁；必须在多 hart 输出前调用。
void console_init(void) {
  spinlock_init(&g_console_lock);
  g_console_owner = CONSOLE_NO_OWNER;
  g_console_depth = 0U;
  g_console_ready = 1U;
}

// 获取可重入控制台锁，保护多 hart 控制台输出。
void console_acquire(void) {
  if (!console_is_ready()) {
    return;
  }

  // 控制台锁允许同一 hart 重入，避免 kprintf -> uart_puts_raw 路径自锁。
  if (console_owned_by_current_hart()) {
    g_console_depth++;
    return;
  }

  spin_lock(&g_console_lock);
  g_console_owner = r_mhartid();
  g_console_depth = 1U;
}

// 释放可重入控制台锁。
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

// 直接向 UART 发送一个字符，不获取控制台锁。
int uart_putc_raw(char ch) {
  while ((uart_read_reg(LSR) & LSR_TX_IDLE) == 0) {
  }
  return uart_write_reg(THR, ch);
}

// 直接向 UART 发送字符串，不获取控制台锁。
void uart_puts_raw(const char *s) {
  while (*s) {
    uart_putc_raw(*s++);
  }
}

// 加锁后向 UART 发送一个字符。
int uart_putc(char ch) {
  console_acquire();
  uart_putc_raw(ch);
  console_release();
  return 0;
}

// 加锁后向 UART 发送字符串。
void uart_puts(const char *s) {
  console_acquire();
  uart_puts_raw(s);
  console_release();
}

// 从 UART 软件接收缓冲读取一个字符；无字符时返回 -1。
int uart_getc(void) {
  int ch;

  spin_lock(&g_rx_lock);
  ch = uart_rx_pop();
  spin_unlock(&g_rx_lock);
  return ch;
}

// 从 UART 软件接收缓冲最多读取 count 字节，返回实际读取字节数。
int uart_read(char *buf, uint32_t count) {
  uint32_t total = 0;

  if (buf == NULL) {
    return -1;
  }

  // 输入通常由 uart_isr() 放入环形缓冲；这里再主动 drain 一次硬件 FIFO，
  // 避免前台任务轮询 read() 时因为中断尚未到达而漏读。
  spin_lock(&g_rx_lock);
  uart_rx_drain_hardware_locked();
  while (total < count) {
    int ch = uart_rx_pop();

    if (ch < 0) {
      break;
    }

    buf[total] = (char)ch;
    total++;
  }
  spin_unlock(&g_rx_lock);

  return (int)total;
}

// UART 外部中断处理入口，把硬件 FIFO 中的输入搬入软件缓冲。
void uart_isr(void) {
  spin_lock(&g_rx_lock);
  uart_rx_drain_hardware_locked();
  spin_unlock(&g_rx_lock);
}
