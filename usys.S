#include "syscall.h"

	.text

	.globl gethid
	.balign 4
gethid:
	li	a7, SYS_gethid
	ecall
	ret

	.globl getpid
	.balign 4
getpid:
	li	a7, SYS_getpid
	ecall
	ret

	.globl getppid
	.balign 4
getppid:
	li	a7, SYS_getppid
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

	.globl open
	.balign 4
open:
	li	a7, SYS_open
	ecall
	ret

	.globl close
	.balign 4
close:
	li	a7, SYS_close
	ecall
	ret

	.globl lseek
	.balign 4
lseek:
	li	a7, SYS_lseek
	ecall
	ret

	.globl mkdir
	.balign 4
mkdir:
	li	a7, SYS_mkdir
	ecall
	ret

	.globl unlink
	.balign 4
unlink:
	li	a7, SYS_unlink
	ecall
	ret

	.globl chdir
	.balign 4
chdir:
	li	a7, SYS_chdir
	ecall
	ret

	.globl getcwd
	.balign 4
getcwd:
	li	a7, SYS_getcwd
	ecall
	ret

	.globl readdir
	.balign 4
readdir:
	li	a7, SYS_readdir
	ecall
	ret

	.globl stat
	.balign 4
stat:
	li	a7, SYS_stat
	ecall
	ret

	.globl spawn
	.balign 4
spawn:
	li	a7, SYS_spawn
	ecall
	ret

	.globl spawn_self_image_offset
	.balign 4
spawn_self_image_offset:
	li	a7, SYS_spawn_self_image_offset
	ecall
	ret

	.globl proc_exit
	.balign 4
proc_exit:
	li	a7, SYS_exit
	ecall
1:
	j	1b

	.globl waitpid
	.balign 4
waitpid:
	li	a7, SYS_waitpid
	ecall
	ret

	.globl kill
	.balign 4
kill:
	li	a7, SYS_kill
	ecall
	ret

	.globl ps
	.balign 4
ps:
	li	a7, SYS_ps
	ecall
	ret

	.globl proc_argc
	.balign 4
proc_argc:
	li	a7, SYS_proc_argc
	ecall
	ret

	.globl proc_getarg
	.balign 4
proc_getarg:
	li	a7, SYS_proc_getarg
	ecall
	ret

	.globl yield
	.balign 4
yield:
	li	a7, SYS_yield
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

	.globl hpc_get_policy
	.balign 4
hpc_get_policy:
	li	a7, SYS_sched_get_policy
	ecall
	ret

	.globl hpc_get_task_stats
	.balign 4
hpc_get_task_stats:
	li	a7, SYS_sched_get_task_stats
	ecall
	ret

	.globl prof_reset_user
	.balign 4
prof_reset_user:
	li	a7, SYS_prof_reset
	ecall
	ret

	.globl prof_dump_user
	.balign 4
prof_dump_user:
	li	a7, SYS_prof_dump
	ecall
	ret

	.globl console_edit
	.balign 4
console_edit:
	li	a7, SYS_console_edit
	ecall
	ret

	.globl wait_u32
	.balign 4
wait_u32:
	li	a7, SYS_wait_u32
	ecall
	ret

	.globl wake_u32
	.balign 4
wake_u32:
	li	a7, SYS_wake_u32
	ecall
	ret

	.end
