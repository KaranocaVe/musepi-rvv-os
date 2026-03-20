extern void uart_init(void);
extern void uart_puts(char *s);

void start_kernel(void)
{
	uart_init();
	uart_puts("Hello, RVOS!\n");
	uart_puts("My Name is FanJiaYi\n");
	uart_puts("My Name is LueShuWu\n");
	uart_puts("My Name is RanZeyu\n");
	uart_puts("My Name is YangXinYu\n");
	uart_puts("My Name is ZhouShiJun\n");

	while (1) {}; // stop here!
}
