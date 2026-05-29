#ifndef __SYSCALL_H__
#define __SYSCALL_H__

#define SYS_gethid 1
#define SYS_write 2
#define SYS_read 3
#define SYS_getcycle 4
#define SYS_stats_reset 5
#define SYS_stats_dump 6
#define SYS_sched_set_policy 7
#define SYS_sched_get_stats 8
#define SYS_sched_get_task_stats 9
#define SYS_getpid 10
#define SYS_getppid 11
#define SYS_spawn 12
#define SYS_exit 13
#define SYS_waitpid 14
#define SYS_kill 15
#define SYS_ps 16
#define SYS_proc_argc 17
#define SYS_proc_getarg 18
#define SYS_open 19
#define SYS_close 20
#define SYS_lseek 21
#define SYS_mkdir 22
#define SYS_unlink 23
#define SYS_chdir 24
#define SYS_getcwd 25
#define SYS_readdir 26
#define SYS_stat 27
#define SYS_sched_get_policy 28
#define SYS_yield 29
#define SYS_spawn_self_image_offset 30
#define SYS_prof_reset 31
#define SYS_prof_dump 32
#define SYS_console_edit 33
#define SYS_wait_u32 34
#define SYS_wake_u32 35

#endif // __SYSCALL_H__
