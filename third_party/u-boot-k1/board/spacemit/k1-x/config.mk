# SPDX-License-Identifier: GPL-2.0+
#
# Copyright (c) 2022-2024 Spacemit, Inc


# Add 4KB header for u-boot-spl.bin
quiet_cmd_build_spl_platform = BUILD   $2
cmd_build_spl_platform = \
	mkdir -p $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs && \
	cp $(objtree)/$3 \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/ && \
	cp -R $(srctree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/. \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/ && \
	python3 $(srctree)/tools/build_binary_file.py \
		-c $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/fsbl.json \
		-o $(objtree)/FSBL.bin; \
	python3 $(srctree)/tools/build_binary_file.py \
		-c $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/bootinfo_spinor.json \
		-o $(objtree)/bootinfo_spinor.bin; \
	python3 $(srctree)/tools/build_binary_file.py \
		-c $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/bootinfo_spinand.json \
		-o $(objtree)/bootinfo_spinand.bin; \
	python3 $(srctree)/tools/build_binary_file.py \
		-c $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/bootinfo_emmc.json \
		-o $(objtree)/bootinfo_emmc.bin; \
	python3 $(srctree)/tools/build_binary_file.py \
		-c $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/bootinfo_sd.json \
		-o $(objtree)/bootinfo_sd.bin && \
	rm -rf $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs && \
	rm -f $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/u-boot-spl.bin

quiet_cmd_build_itb = BUILD   $2
cmd_build_itb = \
	mkdir -p $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs && \
	mkdir -p $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/dtb && \
	cp $(objtree)/arch/$(ARCH)/dts/*.dtb $(objtree)/ &&\
	cp $(objtree)/arch/$(ARCH)/dts/*.dtb \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/dtb/ && \
	cp $(objtree)/u-boot-nodtb.bin \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/ && \
	cp $(srctree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/uboot_fdt.its \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/ && \
	$(objtree)/tools/mkimage -f \
		$(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs/uboot_fdt.its \
		-r $(objtree)/$2;\
	rm -rf $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/dtb && \
	rm -rf $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs && \
	rm -f $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/u-boot-nodtb.bin

quiet_cmd_build_default_env = BUILD   $2
cmd_build_default_env = \
	$(srctree)/scripts/get_default_envs.sh $(objtree) > $(objtree)/u-boot-env-default.txt && \
	$(objtree)/tools/mkenvimage -s $(CONFIG_ENV_SIZE) -o $(objtree)/u-boot-env-default.bin \
		$(objtree)/u-boot-env-default.txt

MRPROPER_FILES += $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/u-boot-nodtb.bin
MRPROPER_FILES += $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/u-boot-spl.bin
MRPROPER_FILES += $(objtree)/u-boot.itb $(objtree)/FSBL.bin $(objtree)/u-boot-env-default.*
MRPROPER_FILES += $(objtree)/bootinfo_spinor.bin $(objtree)/bootinfo_spinand.bin $(objtree)/bootinfo_emmc.bin $(objtree)/bootinfo_sd.bin
MRPROPER_FILES += $(objtree)/k1-x_evb.dtb $(objtree)/k1-x_deb2.dtb $(objtree)/k1-x_deb1.dtb $(objtree)/k1-x_spl.dtb
MRPROPER_DIRS += $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/dtb
MRPROPER_DIRS += $(objtree)/board/$(CONFIG_SYS_VENDOR)/$(CONFIG_SYS_BOARD)/configs

u-boot.itb: u-boot-nodtb.bin u-boot-dtb.bin u-boot.dtb FORCE
	$(call if_changed,build_itb,$@)

ifneq ($(CONFIG_SPL_BUILD),)
INPUTS-y += FSBL.bin

FSBL.bin: spl/u-boot-spl.bin FORCE
	$(call if_changed,build_spl_platform,$@,$<)
else
INPUTS-y += u-boot-env-default.bin
u-boot-env-default.bin: u-boot-nodtb.bin FORCE
	$(call if_changed,build_default_env,$@)
endif
