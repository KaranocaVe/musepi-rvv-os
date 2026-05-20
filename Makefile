TOOLCHAIN ?= llvm
PLATFORM ?= qemu-virt-rv64
OUTPUT_PATH ?= out/$(PLATFORM)
RVV ?= n
RVV_CONTEXT_CORRUPT ?= n
TIMER_VERBOSE_TICKS ?= n
TASK_PROFILE ?= qemu-k1-aligned-int
# 默认走 benchmark-first；显式传 TASK_USER_MODE=legacy 才保留交互提示。
TASK_USER_MODE ?= benchmark

ifeq ($(PLATFORM),qemu-virt-rv32)
ARCH_XLEN := 32
ARCH_MARCH ?= rv32ima_zicsr_zifencei
ARCH_ABI ?= ilp32
QEMU ?= qemu-system-riscv32
QEMU_SMP ?= 3
PLATFORM_CPPFLAGS += -DCONFIG_PLATFORM_QEMU_VIRT_RV32=1
QEMU_SUPPORTED := 1
else ifeq ($(PLATFORM),qemu-virt-rv64)
ARCH_XLEN := 64
ARCH_MARCH ?= rv64ima_zicsr_zifencei
ARCH_ABI ?= lp64
QEMU ?= qemu-system-riscv64
QEMU_SMP ?= 8
PLATFORM_CPPFLAGS += -DCONFIG_PLATFORM_QEMU_VIRT_RV64=1
QEMU_SUPPORTED := 1
else ifeq ($(PLATFORM),k1)
ARCH_XLEN := 64
ARCH_MARCH ?= rv64ima_zicsr_zifencei
ARCH_ABI ?= lp64
PLATFORM_CPPFLAGS += -DCONFIG_PLATFORM_K1=1
# 这里默认把 K1 内核直接链接到 U-Boot 当前可稳定执行的低地址 staging 区。
# 对这块板子的 bootelf 来说，4 GiB 以上的 PT_LOAD 目标地址并不稳定；
# 如需实验其他装载地址，可在命令行传入 RAM_BASE_OVERRIDE 覆盖。
RAM_BASE_OVERRIDE ?= 0x11000000
QEMU_SUPPORTED := 0
else
$(error unsupported PLATFORM '$(PLATFORM)')
endif

ifdef RAM_BASE_OVERRIDE
PLATFORM_CPPFLAGS += -DPLATFORM_RAM_BASE=$(RAM_BASE_OVERRIDE)
endif

ifdef RAM_LENGTH_OVERRIDE
PLATFORM_CPPFLAGS += -DPLATFORM_RAM_LENGTH=$(RAM_LENGTH_OVERRIDE)
endif

COMMON_CFLAGS += -ffreestanding -fno-builtin -fno-stack-protector
COMMON_CFLAGS += -fno-pic -fno-omit-frame-pointer -g -Wall -Wextra
COMMON_CFLAGS += -mcmodel=medany -mno-relax
COMMON_CFLAGS += -MMD -MP

ifeq ($(RVV),y)
ARCH_MARCH := $(ARCH_MARCH)_v
PLATFORM_CPPFLAGS += -DCONFIG_RVV=1
ifeq ($(RVV_CONTEXT_CORRUPT),y)
PLATFORM_CPPFLAGS += -DCONFIG_RVV_CONTEXT_CORRUPT=1
endif
else
endif

PLATFORM_CPPFLAGS += -DTASK_PROFILE_NAME=\"$(TASK_PROFILE)\"
PLATFORM_CPPFLAGS += -DTASK_USER_MODE=\"$(TASK_USER_MODE)\"

ifeq ($(RVV),y)
ifeq ($(ARCH_XLEN),32)
QEMU_CPU ?= max32,v=true,vlen=128,elen=32
else
QEMU_CPU ?= max,v=true,vlen=128,elen=64
QEMU_SMP := 8
endif
else
ifeq ($(ARCH_XLEN),32)
QEMU_CPU ?= rv32
else
QEMU_CPU ?= rv64
endif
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
LD = $(CC) -fuse-ld=lld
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
DEPS := $(OBJS:.o=.d)
CONFIG_STAMP := $(OUTPUT_PATH)/.build-config
CONFIG_STAMP_TMP := $(OUTPUT_PATH)/.build-config.tmp

ELF = ${OUTPUT_PATH}/os.elf
BIN = ${OUTPUT_PATH}/os.bin
K1_SD_IMAGE_OUT ?= $(OUTPUT_PATH)/task-sd-image
K1_SD_IMAGE_SIZE_MB ?= 512
K1_TASK_DTB ?= ../.tmp/k1-x_MUSE-Pi-Pro.dtb
K1_TASK_ENV_TEMPLATE ?= ./boot/env_k1-x-task-sd.txt
LLD ?= /opt/homebrew/bin/ld.lld
OPENSSL_PREFIX ?= /opt/homebrew/opt/openssl@3
LLVM_AR ?= $(LLVM_PREFIX)llvm-ar
LLVM_NM ?= $(LLVM_PREFIX)llvm-nm
LLVM_STRIP ?= $(LLVM_PREFIX)llvm-strip
LLVM_READELF ?= $(LLVM_PREFIX)llvm-readelf
UBOOT_K1_SRC ?= ./third_party/u-boot-k1
UBOOT_K1_OUT ?= $(OUTPUT_PATH)/uboot
UBOOT_K1_DEFCONFIG ?= k1_defconfig
UBOOT_K1_ENV_FILE ?= $(abspath $(UBOOT_K1_OUT))/task-k1-default-env.txt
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

.DEFAULT_GOAL := all
all: ${OUTPUT_PATH} ${ELF}

${OUTPUT_PATH}:
	@${MKDIR} $@

$(CONFIG_STAMP): | ${OUTPUT_PATH}
	@printf '%s\n' \
		'PLATFORM=$(PLATFORM)' \
		'TOOLCHAIN=$(TOOLCHAIN)' \
		'ARCH_XLEN=$(ARCH_XLEN)' \
		'ARCH_MARCH=$(ARCH_MARCH)' \
		'ARCH_ABI=$(ARCH_ABI)' \
		'QEMU_SMP=$(QEMU_SMP)' \
		'QEMU_CPU=$(QEMU_CPU)' \
		'RVV=$(RVV)' \
		'RVV_CONTEXT_CORRUPT=$(RVV_CONTEXT_CORRUPT)' \
		'TIMER_VERBOSE_TICKS=$(TIMER_VERBOSE_TICKS)' \
		'TASK_PROFILE=$(TASK_PROFILE)' \
		'TASK_USER_MODE=$(TASK_USER_MODE)' \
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

${ELF}: ${OBJS}
	${CC} ${CPPFLAGS} -E -P -x c os.ld > ${OUTPUT_PATH}/os.ld.generated
	${LD} ${CFLAGS} ${LDFLAGS} -o ${ELF} $^
	${OBJCOPY} -O binary ${ELF} ${BIN}

${OUTPUT_PATH}/%.o : %.c $(CONFIG_STAMP) | ${OUTPUT_PATH}
	${CC} ${CPPFLAGS} ${CFLAGS} -c -o $@ $<

${OUTPUT_PATH}/%.o : %.S $(CONFIG_STAMP) | ${OUTPUT_PATH}
	${CC} ${CPPFLAGS} ${CFLAGS} -c -o $@ $<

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

.PHONY : opensbi-k1
opensbi-k1:
	@if [ "$(PLATFORM)" != "k1" ]; then \
		echo "error: opensbi-k1 requires PLATFORM=k1"; \
		exit 1; \
	fi
	@if ! command -v docker >/dev/null 2>&1; then \
		echo "error: docker is required for opensbi-k1"; \
		exit 1; \
	fi
	@${MKDIR} "$(OPENSBI_K1_OUT)"
	@docker build -t "$(K1_BUILD_DOCKER_IMAGE)" -f "$(K1_BUILD_DOCKERFILE)" .
	@docker run --rm \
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
	@if ! command -v docker >/dev/null 2>&1; then \
		echo "error: docker is required for uboot-k1"; \
		exit 1; \
	fi
	@${RM} "$(UBOOT_K1_OUT)"
	@${MKDIR} "$(UBOOT_K1_OUT)"
	@cp "$(abspath $(K1_TASK_ENV_TEMPLATE))" "$(UBOOT_K1_ENV_FILE)"
	@docker build -t "$(K1_BUILD_DOCKER_IMAGE)" -f "$(K1_BUILD_DOCKERFILE)" .
	@docker run --rm \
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
