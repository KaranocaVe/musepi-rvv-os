#include "syscall.h"

	.text

	.globl gethid
	.balign 4
gethid:
	li	a7, SYS_gethid
	ecall
	ret

	.globl write
	.balign 4
write:
	li	a7, SYS_write
	ecall
	ret

	.globl read
	.balign 4
read:
	li	a7, SYS_read
	ecall
	ret

	.end
