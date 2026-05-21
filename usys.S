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

	.globl getcycle
	.balign 4
getcycle:
	li	a7, SYS_getcycle
	ecall
	ret

	.globl stats_reset
	.balign 4
stats_reset:
	li	a7, SYS_stats_reset
	ecall
	ret

	.globl stats_dump
	.balign 4
stats_dump:
	li	a7, SYS_stats_dump
	ecall
	ret

	.globl hpc_set_policy
	.balign 4
hpc_set_policy:
	li	a7, SYS_sched_set_policy
	ecall
	ret

	.globl hpc_get_stats
	.balign 4
hpc_get_stats:
	li	a7, SYS_sched_get_stats
	ecall
	ret

	.globl hpc_get_task_stats
	.balign 4
hpc_get_task_stats:
	li	a7, SYS_sched_get_task_stats
	ecall
	ret

	.end
