TOOLCHAIN ?= llvm
PLATFORM ?= qemu-virt-rv64
RVV_CONTEXT_CORRUPT ?= n
TIMER_VERBOSE_TICKS ?= n
TASK_PROFILE ?= qemu-k1-aligned-int
TASK_BENCH_WARMUP ?= 1
TASK_BENCH_SAMPLES ?= 5
# 默认进入 shell；其余模式保留给专用验证入口。
TASK_USER_MODE ?= shell
TASK_SCHED_POLICY ?= baseline
RVV_DEFAULT := n

ifeq ($(PLATFORM),qemu-virt-rv64)
ARCH_XLEN := 64
ARCH_MARCH_BASE ?= rv64ima_zicsr_zifencei
ARCH_ABI ?= lp64
QEMU ?= qemu-system-riscv64
QEMU_SMP ?= 8
PLATFORM_CPPFLAGS += -DCONFIG_PLATFORM_QEMU_VIRT_RV64=1
QEMU_SUPPORTED := 1
else ifeq ($(PLATFORM),k1)
ARCH_XLEN := 64
ARCH_MARCH_BASE ?= rv64ima_zicsr_zifencei
ARCH_ABI ?= lp64
RVV_DEFAULT := y
PLATFORM_CPPFLAGS += -DCONFIG_PLATFORM_K1=1
# 这里默认把 K1 内核直接链接到 U-Boot 当前可稳定执行的低地址 staging 区。
# 对这块板子的 bootelf 来说，4 GiB 以上的 PT_LOAD 目标地址并不稳定；
# 如需实验其他装载地址，可在命令行传入 RAM_BASE_OVERRIDE 覆盖。
RAM_BASE_OVERRIDE ?= 0x11000000
QEMU_SUPPORTED := 0
else
$(error unsupported PLATFORM '$(PLATFORM)')
endif

RVV ?= $(RVV_DEFAULT)

ifeq ($(filter y n,$(RVV)),)
$(error RVV must be 'y' or 'n', got '$(RVV)')
endif

ifeq ($(PLATFORM),k1)
ifeq ($(RVV),y)
OUTPUT_PATH_DEFAULT := out/k1
else
# K1 硬件默认支持 RVV；只有显式要求标量构建时才分流到独立产物目录。
OUTPUT_PATH_DEFAULT := out/k1-scalar
endif
else
OUTPUT_PATH_DEFAULT := out/$(PLATFORM)
endif

OUTPUT_PATH ?= $(OUTPUT_PATH_DEFAULT)

ifdef RAM_BASE_OVERRIDE
PLATFORM_CPPFLAGS += -DPLATFORM_RAM_BASE=$(RAM_BASE_OVERRIDE)
endif

ifdef RAM_LENGTH_OVERRIDE
PLATFORM_CPPFLAGS += -DPLATFORM_RAM_LENGTH=$(RAM_LENGTH_OVERRIDE)
endif

COMMON_CFLAGS += -ffreestanding -fno-builtin -fno-stack-protector
COMMON_CFLAGS += -fno-pic -fno-omit-frame-pointer -g -Wall -Wextra
COMMON_CFLAGS += -mcmodel=medany -mno-relax
COMMON_CFLAGS += -fno-jump-tables
COMMON_CFLAGS += -MMD -MP

ARCH_MARCH := $(ARCH_MARCH_BASE)
RVV_ARCH_CFLAGS :=

ifeq ($(RVV),y)
PLATFORM_CPPFLAGS += -DCONFIG_RVV=1
# 这些文件需要显式写 RVV 内联汇编/汇编，但不接受编译器自动向量化。
RVV_ARCH_CFLAGS += -march=$(ARCH_MARCH_BASE)_v -mabi=$(ARCH_ABI)
RVV_ARCH_CFLAGS += -fno-vectorize -fno-slp-vectorize
ifeq ($(RVV_CONTEXT_CORRUPT),y)
PLATFORM_CPPFLAGS += -DCONFIG_RVV_CONTEXT_CORRUPT=1
endif
else
endif

PLATFORM_CPPFLAGS += -DTASK_PROFILE_NAME=\"$(TASK_PROFILE)\"
PLATFORM_CPPFLAGS += -DTASK_BENCH_WARMUP=$(TASK_BENCH_WARMUP)
PLATFORM_CPPFLAGS += -DTASK_BENCH_SAMPLES=$(TASK_BENCH_SAMPLES)
PLATFORM_CPPFLAGS += -DTASK_USER_MODE=\"$(TASK_USER_MODE)\"
PLATFORM_CPPFLAGS += -DTASK_SCHED_POLICY_NAME=\"$(TASK_SCHED_POLICY)\"

ifeq ($(RVV),y)
QEMU_CPU ?= max,v=true,vlen=128,elen=64
QEMU_SMP := 8
else
QEMU_CPU ?= rv64
endif

ifeq ($(TIMER_VERBOSE_TICKS),y)
PLATFORM_CPPFLAGS += -DCONFIG_TIMER_VERBOSE_TICKS=1
endif

COMMON_CFLAGS += -march=$(ARCH_MARCH) -mabi=$(ARCH_ABI)

ifeq ($(QEMU_SUPPORTED),1)
PLATFORM_CPPFLAGS += -DPLATFORM_ACTIVE_HARTS=$(QEMU_SMP)
endif

ifeq ($(TOOLCHAIN),llvm)
LLVM_PREFIX ?= /opt/homebrew/opt/llvm/bin/
CLANG ?= $(LLVM_PREFIX)clang
CC = $(CLANG) --target=riscv$(ARCH_XLEN)-unknown-elf
LLD ?= /opt/homebrew/bin/ld.lld
LD = $(CC) -B$(dir $(LLD)) -fuse-ld=lld
OBJCOPY ?= $(LLVM_PREFIX)llvm-objcopy
OBJDUMP ?= $(LLVM_PREFIX)llvm-objdump
else ifeq ($(TOOLCHAIN),gnu)
CROSS_COMPILE ?= riscv64-unknown-elf-
CC = $(CROSS_COMPILE)gcc
LD = $(CC)
OBJCOPY ?= $(CROSS_COMPILE)objcopy
OBJDUMP ?= $(CROSS_COMPILE)objdump
else
$(error unsupported TOOLCHAIN '$(TOOLCHAIN)')
endif

CPPFLAGS += $(PLATFORM_CPPFLAGS)
CFLAGS += $(COMMON_CFLAGS)
LDFLAGS += -nostdlib -Wl,-T,$(OUTPUT_PATH)/os.ld.generated
LDFLAGS += -Wl,-Map,$(OUTPUT_PATH)/os.map

QFLAGS = -nographic -smp $(QEMU_SMP) -machine virt
ifeq ($(QEMU_SUPPORTED),1)
QFLAGS += -cpu $(QEMU_CPU)
endif

GDB ?= $(strip $(shell \
	if command -v gdb-multiarch >/dev/null 2>&1; then \
		echo gdb-multiarch; \
	elif command -v riscv64-unknown-elf-gdb >/dev/null 2>&1; then \
		echo riscv64-unknown-elf-gdb; \
	elif command -v gdb >/dev/null 2>&1; then \
		echo gdb; \
	fi))
GDBINIT ?= gdbinit
MKDIR = mkdir -p
RM = rm -rf

SRCS_ASM = \
	start.S \
	mem.S \
	entry.S \
	usys.S \

SRCS_C = \
	kernel.c \
	uart.c \
	format.c \
	printf.c \
	page.c \
	sched.c \
	proc.c \
	memfs.c \
	trap.c \
	plic.c \
	lock.c \
	timer.c \
	syscall.c \
	prof.c \
	hpc_runtime.c \
	schedcmp_runtime.c \
	hpc_bench.c \
	hpc_emit.c \
	userlib.c \
	user_rvv.c \
	user_programs.c \
	user_boot.c \
	shell.c \

OBJS_ASM := $(addprefix ${OUTPUT_PATH}/, $(patsubst %.S, %.o, ${SRCS_ASM}))
OBJS_C   := $(addprefix ${OUTPUT_PATH}/, $(patsubst %.c, %.o, ${SRCS_C}))
USERPROG_NAMES := echo spin cat writefile bench hpc schedcmp
USERPROG_OUTPUT_DIR := $(OUTPUT_PATH)/userprog
USERPROG_EMBED_DIR := $(OUTPUT_PATH)/embed
USERPROG_ELFS := $(addprefix $(USERPROG_OUTPUT_DIR)/,$(addsuffix .elf,$(USERPROG_NAMES)))
USERPROG_IMGS := $(addprefix $(USERPROG_OUTPUT_DIR)/,$(addsuffix .img,$(USERPROG_NAMES)))
USERPROG_BINS := $(addprefix $(USERPROG_OUTPUT_DIR)/,$(addsuffix .bin,$(USERPROG_NAMES)))
USERPROG_SYMS := $(addprefix $(USERPROG_OUTPUT_DIR)/,$(addsuffix .sym,$(USERPROG_NAMES)))
USERPROG_EMBED_SRCS := $(addprefix $(USERPROG_EMBED_DIR)/user_,$(addsuffix .S,$(USERPROG_NAMES)))
USERPROG_SYM_EMBED_SRCS := $(addprefix $(USERPROG_EMBED_DIR)/user_,$(addsuffix _sym.S,$(USERPROG_NAMES)))
USERPROG_EMBED_OBJS := $(addprefix $(USERPROG_EMBED_DIR)/user_,$(addsuffix .o,$(USERPROG_NAMES)))
USERPROG_SYM_EMBED_OBJS := $(addprefix $(USERPROG_EMBED_DIR)/user_,$(addsuffix _sym.o,$(USERPROG_NAMES)))
OBJS = ${OBJS_ASM} ${OBJS_C} $(USERPROG_EMBED_OBJS) $(USERPROG_SYM_EMBED_OBJS)
DEPS := $(OBJS:.o=.d)
CONFIG_STAMP := $(OUTPUT_PATH)/.build-config
CONFIG_STAMP_TMP := $(OUTPUT_PATH)/.build-config.tmp

ELF = ${OUTPUT_PATH}/os.elf
BIN = ${OUTPUT_PATH}/os.bin
K1_SD_IMAGE_OUT ?= $(OUTPUT_PATH)/task-sd-image
K1_SD_IMAGE_SIZE_MB ?= 512
K1_TASK_ENV_TEMPLATE ?= ./boot/env_k1-x-task-sd.txt
OPENSSL_PREFIX ?= /opt/homebrew/opt/openssl@3
LLVM_AR ?= $(LLVM_PREFIX)llvm-ar
LLVM_NM ?= $(LLVM_PREFIX)llvm-nm
LLVM_STRIP ?= $(LLVM_PREFIX)llvm-strip
LLVM_READELF ?= $(LLVM_PREFIX)llvm-readelf
UBOOT_K1_SRC ?= ./third_party/u-boot-k1
UBOOT_K1_OUT ?= $(OUTPUT_PATH)/uboot
UBOOT_K1_DEFCONFIG ?= k1_defconfig
UBOOT_K1_ENV_FILE ?= $(abspath $(UBOOT_K1_OUT))/task-k1-default-env.txt
K1_TASK_DTB ?= $(UBOOT_K1_OUT)/arch/riscv/dts/k1-x_MUSE-Pi-Pro.dtb
OPENSBI_K1_SRC ?= ./third_party/opensbi-k1
OPENSBI_K1_OUT ?= $(OUTPUT_PATH)/opensbi
OPENSBI_K1_DEFCONFIG ?= k1_defconfig
OPENSBI_K1_ITS ?= ./build/docker/opensbi-k1/fw_dynamic.its.in
OPENSBI_K1_DOCKER_SCRIPT ?= ./build/docker/opensbi-k1/build-opensbi-k1.sh
K1_OPENSBI_SOURCE ?= $(OPENSBI_K1_OUT)/fw_dynamic.itb
K1_BOOTINFO_SD ?= $(UBOOT_K1_OUT)/bootinfo_sd.bin
K1_FSBL ?= $(UBOOT_K1_OUT)/FSBL.bin
K1_BASE_ENV ?= $(UBOOT_K1_OUT)/u-boot-env-default.bin
K1_OPENSBI ?= $(UBOOT_K1_OUT)/fw_dynamic.itb
K1_UBOOT ?= $(UBOOT_K1_OUT)/u-boot.itb
K1_BUILD_DOCKER_IMAGE ?= musepi-task-k1-build:latest
K1_BUILD_DOCKERFILE ?= ./build/docker/Dockerfile.k1-cross
K1_BUILD_DOCKER_WORKDIR ?= $(abspath .)
UBOOT_K1_DOCKER_SCRIPT ?= ./build/docker/uboot-k1/build-uboot-k1.sh
DOCKER ?= /usr/local/bin/docker
CLANG_FORMAT ?= /opt/homebrew/opt/llvm/bin/clang-format
RUFF ?= /opt/homebrew/Caskroom/miniconda/base/bin/ruff
FMT_C_FILES := $(shell find . \
	-path './third_party' -prune -o \
	-path './out' -prune -o \
	-type f \( -name '*.c' -o -name '*.h' \) -print)
FMT_PY_FILES := $(shell find . \
	-path './third_party' -prune -o \
	-path './out' -prune -o \
	-type f -name '*.py' -print)

ifeq ($(PLATFORM),k1)
# K1 的主交付物是可写卡的 SD 镜像；无显式目标时默认直接打包镜像。
.DEFAULT_GOAL := package-k1-sd-image
else
.DEFAULT_GOAL := all
endif
all: ${OUTPUT_PATH} ${ELF}

.PHONY: FORCE
FORCE:

${OUTPUT_PATH}:
	@${MKDIR} $@

$(CONFIG_STAMP): FORCE | ${OUTPUT_PATH}
	@printf '%s\n' \
		'PLATFORM=$(PLATFORM)' \
		'TOOLCHAIN=$(TOOLCHAIN)' \
		'ARCH_XLEN=$(ARCH_XLEN)' \
		'ARCH_MARCH=$(ARCH_MARCH)' \
		'ARCH_ABI=$(ARCH_ABI)' \
		'QEMU_SMP=$(QEMU_SMP)' \
		'QEMU_CPU=$(QEMU_CPU)' \
		'RVV=$(RVV)' \
		'RVV_ARCH_CFLAGS=$(RVV_ARCH_CFLAGS)' \
		'RVV_CONTEXT_CORRUPT=$(RVV_CONTEXT_CORRUPT)' \
		'TIMER_VERBOSE_TICKS=$(TIMER_VERBOSE_TICKS)' \
		'TASK_PROFILE=$(TASK_PROFILE)' \
		'TASK_BENCH_WARMUP=$(TASK_BENCH_WARMUP)' \
		'TASK_BENCH_SAMPLES=$(TASK_BENCH_SAMPLES)' \
		'TASK_USER_MODE=$(TASK_USER_MODE)' \
		'TASK_SCHED_POLICY=$(TASK_SCHED_POLICY)' \
		'RAM_BASE_OVERRIDE=$(RAM_BASE_OVERRIDE)' \
		'RAM_LENGTH_OVERRIDE=$(RAM_LENGTH_OVERRIDE)' \
		'CPPFLAGS=$(CPPFLAGS)' \
		'CFLAGS=$(CFLAGS)' \
		'LDFLAGS=$(LDFLAGS)' \
		> "$(CONFIG_STAMP_TMP)"
	@if [ ! -f "$@" ] || ! cmp -s "$(CONFIG_STAMP_TMP)" "$@"; then \
		mv "$(CONFIG_STAMP_TMP)" "$@"; \
	else \
		rm -f "$(CONFIG_STAMP_TMP)"; \
	fi

${ELF}: $(CONFIG_STAMP) ${OBJS}
	${CC} ${CPPFLAGS} -E -P -x c os.ld > ${OUTPUT_PATH}/os.ld.generated
	${LD} ${CFLAGS} ${LDFLAGS} -o ${ELF} ${OBJS}
	${OBJCOPY} -O binary ${ELF} ${BIN}

$(USERPROG_OUTPUT_DIR) $(USERPROG_EMBED_DIR):
	@${MKDIR} $@

USERPROG_SUPPORT_COMMON := userprog_runtime.c userlib.c usys.S format.c
USERPROG_SUPPORT_HPC := hpc_runtime.c hpc_bench.c hpc_emit.c user_rvv.c
USERPROG_SUPPORT_SCHEDCMP := schedcmp_runtime.c user_rvv.c

$(USERPROG_OUTPUT_DIR)/%.elf: userprog_%.c $(USERPROG_SUPPORT_COMMON) userprog.ld $(CONFIG_STAMP) | $(USERPROG_OUTPUT_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 $(if $(filter hpc schedcmp,$*),$(RVV_ARCH_CFLAGS),) -c -o "$(USERPROG_OUTPUT_DIR)/$*.main.o" "userprog_$*.c"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/runtime.o" userprog_runtime.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/userlib.o" userlib.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/format.o" format.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/usys.o" usys.S
	@if [ "$*" = "hpc" ]; then \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 $(RVV_ARCH_CFLAGS) -c -o "$(USERPROG_OUTPUT_DIR)/hpc_runtime.o" hpc_runtime.c; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/hpc_bench.o" hpc_bench.c; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/hpc_emit.o" hpc_emit.c; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 $(RVV_ARCH_CFLAGS) -c -o "$(USERPROG_OUTPUT_DIR)/user_rvv.o" user_rvv.c; \
	elif [ "$*" = "schedcmp" ]; then \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/schedcmp_runtime.o" schedcmp_runtime.c; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -c -o "$(USERPROG_OUTPUT_DIR)/hpc_emit.o" hpc_emit.c; \
		$(CC) $(CPPFLAGS) $(CFLAGS) -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 $(RVV_ARCH_CFLAGS) -c -o "$(USERPROG_OUTPUT_DIR)/user_rvv.o" user_rvv.c; \
	fi
	$(LD) $(CFLAGS) -Wl,--gc-sections -nostdlib -Wl,-T,$(abspath userprog.ld) -o "$@" \
		"$(USERPROG_OUTPUT_DIR)/$*.main.o" \
		"$(USERPROG_OUTPUT_DIR)/runtime.o" \
		"$(USERPROG_OUTPUT_DIR)/userlib.o" \
		"$(USERPROG_OUTPUT_DIR)/format.o" \
		"$(USERPROG_OUTPUT_DIR)/usys.o" \
		$(if $(filter hpc,$*),"$(USERPROG_OUTPUT_DIR)/hpc_runtime.o" "$(USERPROG_OUTPUT_DIR)/hpc_bench.o" "$(USERPROG_OUTPUT_DIR)/hpc_emit.o" "$(USERPROG_OUTPUT_DIR)/user_rvv.o",) \
		$(if $(filter schedcmp,$*),"$(USERPROG_OUTPUT_DIR)/schedcmp_runtime.o" "$(USERPROG_OUTPUT_DIR)/hpc_emit.o" "$(USERPROG_OUTPUT_DIR)/user_rvv.o",)

$(USERPROG_OUTPUT_DIR)/%.bin: $(USERPROG_OUTPUT_DIR)/%.elf | $(USERPROG_OUTPUT_DIR)
	$(OBJCOPY) -O binary --only-section=.text --only-section=.rodata --only-section=.data "$<" "$@"

$(USERPROG_OUTPUT_DIR)/%.img: $(USERPROG_OUTPUT_DIR)/%.elf $(USERPROG_OUTPUT_DIR)/%.bin | $(USERPROG_OUTPUT_DIR)
	python3 ./tools/build_user_program_image.py \
		--elf "$<" \
		--text-bin "$(USERPROG_OUTPUT_DIR)/$*.bin" \
		--llvm-readelf "$(LLVM_READELF)" \
		--out "$@"

$(USERPROG_OUTPUT_DIR)/%.sym: $(USERPROG_OUTPUT_DIR)/%.elf | $(USERPROG_OUTPUT_DIR)
	python3 ./tools/build_user_program_symbols.py \
		--elf "$<" \
		--llvm-readelf "$(LLVM_READELF)" \
		--out "$@"

$(USERPROG_EMBED_DIR)/user_%.S: $(USERPROG_OUTPUT_DIR)/%.img | $(USERPROG_EMBED_DIR)
	@printf '%s\n' \
		'.section .rodata' \
		'.balign 8' \
		'.global g_userprog_$*_image' \
		'.global g_userprog_$*_image_end' \
		'g_userprog_$*_image:' \
		'.incbin "$(abspath $(USERPROG_OUTPUT_DIR)/$*.img)"' \
		'g_userprog_$*_image_end:' \
		> "$@"

$(USERPROG_EMBED_DIR)/user_%_sym.S: $(USERPROG_OUTPUT_DIR)/%.sym | $(USERPROG_EMBED_DIR)
	@printf '%s\n' \
		'.section .rodata' \
		'.balign 8' \
		'.global g_userprog_$*_symtab' \
		'.global g_userprog_$*_symtab_end' \
		'g_userprog_$*_symtab:' \
		'.incbin "$(abspath $(USERPROG_OUTPUT_DIR)/$*.sym)"' \
		'g_userprog_$*_symtab_end:' \
		> "$@"

$(USERPROG_EMBED_DIR)/user_%.o: $(USERPROG_EMBED_DIR)/user_%.S | $(USERPROG_EMBED_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

$(USERPROG_EMBED_DIR)/user_%_sym.o: $(USERPROG_EMBED_DIR)/user_%_sym.S | $(USERPROG_EMBED_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

${OUTPUT_PATH}/%.o : %.c $(CONFIG_STAMP) | ${OUTPUT_PATH}
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

${OUTPUT_PATH}/%.o : %.S $(CONFIG_STAMP) | ${OUTPUT_PATH}
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

ifeq ($(RVV),y)
# 只把显式使用 RVV 指令的文件编译成带 V 扩展目标；其余 supervisor 代码保留
# 标量 ISA，避免编译器在内核路径里偷偷生成向量指令。
${OUTPUT_PATH}/entry.o: CFLAGS += $(RVV_ARCH_CFLAGS)
${OUTPUT_PATH}/kernel.o: CFLAGS += $(RVV_ARCH_CFLAGS)
${OUTPUT_PATH}/user_rvv.o: CFLAGS += $(RVV_ARCH_CFLAGS)
${OUTPUT_PATH}/hpc_service.o: CFLAGS += $(RVV_ARCH_CFLAGS)
${OUTPUT_PATH}/schedcmp_service.o: CFLAGS += $(RVV_ARCH_CFLAGS)
endif

ifeq ($(QEMU_SUPPORTED),1)
run: all
	@${QEMU} -M ? | grep virt >/dev/null || exit
	@echo "Press Ctrl-A and then X to exit QEMU"
	@echo "------------------------------------"
	@${QEMU} ${QFLAGS} -kernel ${ELF}
else
run:
	@echo "error: PLATFORM=$(PLATFORM) has no matching board model in local QEMU"
	@echo "hint: use PLATFORM=qemu-virt-rv64 for smoke tests, then deploy the k1 build on hardware"
	@exit 1
endif

.PHONY : debug
ifeq ($(QEMU_SUPPORTED),1)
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
	if [ -f "${GDBINIT}" ]; then \
		${GDB} ${ELF} -q -x ${GDBINIT}; \
	else \
		${GDB} ${ELF} -q; \
	fi
else
debug:
	@echo "error: debug requires a QEMU-backed platform target"
	@exit 1
endif

.PHONY : code
code: all
	@${OBJDUMP} -S ${ELF} | less

.PHONY : fmt
fmt:
	@if [ ! -x "$(CLANG_FORMAT)" ]; then \
		echo "error: clang-format not found at $(CLANG_FORMAT)"; \
		exit 1; \
	fi
	@"$(CLANG_FORMAT)" -i $(FMT_C_FILES)
	@if [ -x "$(RUFF)" ] && [ -n "$(FMT_PY_FILES)" ]; then \
		"$(RUFF)" format $(FMT_PY_FILES); \
	elif [ -n "$(FMT_PY_FILES)" ]; then \
		echo "warning: ruff not found at $(RUFF); skipping Python formatting"; \
	fi

.PHONY : opensbi-k1
opensbi-k1:
	@if [ "$(PLATFORM)" != "k1" ]; then \
		echo "error: opensbi-k1 requires PLATFORM=k1"; \
		exit 1; \
	fi
	@if [ ! -x "$(DOCKER)" ]; then \
		echo "error: docker is required for opensbi-k1 (DOCKER=$(DOCKER))"; \
		exit 1; \
	fi
	@${MKDIR} "$(OPENSBI_K1_OUT)"
	@"$(DOCKER)" build -t "$(K1_BUILD_DOCKER_IMAGE)" -f "$(K1_BUILD_DOCKERFILE)" .
	@"$(DOCKER)" run --rm \
		-v "$(abspath .)":$(K1_BUILD_DOCKER_WORKDIR) \
		-w $(K1_BUILD_DOCKER_WORKDIR) \
		-e OPENSBI_K1_SRC="$(abspath $(OPENSBI_K1_SRC))" \
		-e OPENSBI_K1_OUT="$(abspath $(OPENSBI_K1_OUT))" \
		-e OPENSBI_K1_DEFCONFIG="$(OPENSBI_K1_DEFCONFIG)" \
		-e OPENSBI_K1_ITS="$(abspath $(OPENSBI_K1_ITS))" \
		"$(K1_BUILD_DOCKER_IMAGE)" \
		bash "$(OPENSBI_K1_DOCKER_SCRIPT)"

.PHONY : uboot-k1
uboot-k1:
	@if [ "$(PLATFORM)" != "k1" ]; then \
		echo "error: uboot-k1 requires PLATFORM=k1"; \
		exit 1; \
	fi
	@if [ ! -x "$(DOCKER)" ]; then \
		echo "error: docker is required for uboot-k1 (DOCKER=$(DOCKER))"; \
		exit 1; \
	fi
	@for attempt in 1 2 3; do \
		if ${RM} "$(UBOOT_K1_OUT)"; then \
			break; \
		fi; \
		if [ "$$attempt" -eq 3 ]; then \
			echo "error: failed to reset $(UBOOT_K1_OUT)"; \
			exit 1; \
		fi; \
		sleep 1; \
	done
	@${MKDIR} "$(UBOOT_K1_OUT)"
	@cp "$(abspath $(K1_TASK_ENV_TEMPLATE))" "$(UBOOT_K1_ENV_FILE)"
	@"$(DOCKER)" build -t "$(K1_BUILD_DOCKER_IMAGE)" -f "$(K1_BUILD_DOCKERFILE)" .
	@"$(DOCKER)" run --rm \
		-v "$(abspath .)":$(K1_BUILD_DOCKER_WORKDIR) \
		-w $(K1_BUILD_DOCKER_WORKDIR) \
		-e UBOOT_K1_SRC="$(abspath $(UBOOT_K1_SRC))" \
		-e UBOOT_K1_OUT="$(abspath $(UBOOT_K1_OUT))" \
		-e UBOOT_K1_DEFCONFIG="$(UBOOT_K1_DEFCONFIG)" \
		-e UBOOT_K1_ENV_FILE="$(UBOOT_K1_ENV_FILE)" \
		"$(K1_BUILD_DOCKER_IMAGE)" \
		bash "$(UBOOT_K1_DOCKER_SCRIPT)"
	@cp "$(abspath $(K1_OPENSBI_SOURCE))" "$(abspath $(K1_OPENSBI))"

.PHONY : package-k1-task-sd
package-k1-task-sd: all
	@if [ "$(PLATFORM)" != "k1" ]; then \
		echo "error: package-k1-task-sd requires PLATFORM=k1"; \
		exit 1; \
	fi
	@$(MAKE) PLATFORM="$(PLATFORM)" TOOLCHAIN="$(TOOLCHAIN)" opensbi-k1
	@$(MAKE) PLATFORM="$(PLATFORM)" TOOLCHAIN="$(TOOLCHAIN)" uboot-k1
	@python3 ./tools/build_k1_task_sd_image.py \
		--out-dir "$(K1_SD_IMAGE_OUT)" \
		--elf "$(ELF)" \
		--bin "$(BIN)" \
		--dtb "$(K1_TASK_DTB)" \
		--env-template "$(K1_TASK_ENV_TEMPLATE)" \
		--base-env "$(K1_BASE_ENV)" \
		--bootinfo "$(K1_BOOTINFO_SD)" \
		--fsbl "$(K1_FSBL)" \
		--opensbi "$(K1_OPENSBI)" \
		--uboot "$(K1_UBOOT)" \
		--image-size-mb "$(K1_SD_IMAGE_SIZE_MB)"

.PHONY : package-k1-sd-image
package-k1-sd-image: package-k1-task-sd

.PHONY : clean
clean:
	@${RM} ${OUTPUT_PATH}

-include $(DEPS)
