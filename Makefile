CROSS_COMPILE = riscv64-unknown-elf-
CFLAGS += -nostdlib -fno-builtin -g -Wall
CFLAGS += -march=rv32g -mabi=ilp32

QEMU = qemu-system-riscv32
QFLAGS = -nographic -smp 3 -machine virt -bios none

GDB ?= $(strip $(shell \
	if command -v gdb-multiarch >/dev/null 2>&1; then \
		echo gdb-multiarch; \
	elif command -v riscv64-unknown-elf-gdb >/dev/null 2>&1; then \
		echo riscv64-unknown-elf-gdb; \
	elif command -v gdb >/dev/null 2>&1; then \
		echo gdb; \
	fi))
GDBINIT = ../os/gdbinit
CC = ${CROSS_COMPILE}gcc
OBJCOPY = ${CROSS_COMPILE}objcopy
OBJDUMP = ${CROSS_COMPILE}objdump
MKDIR = mkdir -p
RM = rm -rf

OUTPUT_PATH = out

SRCS_ASM = \
	start.S \
	mem.S \
	entry.S \
	usys.S \

SRCS_C = \
	kernel.c \
	uart.c \
	printf.c \
	page.c \
	sched.c \
	trap.c \
	plic.c \
	lock.c \
	timer.c \
	syscall.c \
	userlib.c \
	user.c \

OBJS_ASM := $(addprefix ${OUTPUT_PATH}/, $(patsubst %.S, %.o, ${SRCS_ASM}))
OBJS_C   := $(addprefix ${OUTPUT_PATH}/, $(patsubst %.c, %.o, ${SRCS_C}))
OBJS = ${OBJS_ASM} ${OBJS_C}

ELF = ${OUTPUT_PATH}/os.elf
BIN = ${OUTPUT_PATH}/os.bin
LDFLAGS = -T ${OUTPUT_PATH}/os.ld.generated

.DEFAULT_GOAL := all
all: ${OUTPUT_PATH} ${ELF}

${OUTPUT_PATH}:
	@${MKDIR} $@

${ELF}: ${OBJS}
	${CC} -E -P -x c ${CFLAGS} os.ld > ${OUTPUT_PATH}/os.ld.generated
	${CC} ${CFLAGS} ${LDFLAGS} -o ${ELF} $^
	${OBJCOPY} -O binary ${ELF} ${BIN}

${OUTPUT_PATH}/%.o : %.c
	${CC} ${CFLAGS} -c -o $@ $<

${OUTPUT_PATH}/%.o : %.S
	${CC} ${CFLAGS} -c -o $@ $<

run: all
	@${QEMU} -M ? | grep virt >/dev/null || exit
	@echo "Press Ctrl-A and then X to exit QEMU"
	@echo "------------------------------------"
	@${QEMU} ${QFLAGS} -kernel ${ELF}

.PHONY : debug
debug: all
	@if [ -z "${GDB}" ]; then \
		echo "error: no suitable debugger found; tried gdb-multiarch, riscv64-unknown-elf-gdb, and gdb"; \
		exit 1; \
	fi
	@echo "Press Ctrl-C and then input 'quit' to exit GDB"
	@echo "----------------------------------------------"
	@echo "Using debugger: ${GDB}"
	@set -e; \
	qemu_pid=""; \
	trap 'if [ -n "$$qemu_pid" ]; then kill "$$qemu_pid" 2>/dev/null || true; wait "$$qemu_pid" 2>/dev/null || true; fi' EXIT INT TERM; \
	${QEMU} ${QFLAGS} -kernel ${ELF} -s -S & \
	qemu_pid=$$!; \
	sleep 1; \
	${GDB} ${ELF} -q -x ${GDBINIT}

.PHONY : code
code: all
	@${OBJDUMP} -S ${ELF} | less

.PHONY : clean
clean:
	@${RM} ${OUTPUT_PATH}
