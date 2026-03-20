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
#define LCR 3 /* Line Control Register */
#define MCR 4 /* Modem Control Register */
#define LSR 5 /* Line Status Register */
#define MSR 6 /* Modem Status Register */
#define SPR 7 /* ScratchPad Register */

/*
 * LSR 的关键状态位：
 * - bit 0：接收区是否有数据
 * - bit 5：发送寄存器是否空闲，可继续写入
 */
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE  (1 << 5)

#define uart_read_reg(reg) (*(UART_REG(reg)))
#define uart_write_reg(reg, value) (*(UART_REG(reg)) = (value))

void uart_init(void)
{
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
}

int uart_putc(char ch)
{
	while ((uart_read_reg(LSR) & LSR_TX_IDLE) == 0) {}
	return uart_write_reg(THR, ch);
}

void uart_puts(const char *s)
{
	while (*s) {
		uart_putc(*s++);
	}
}

