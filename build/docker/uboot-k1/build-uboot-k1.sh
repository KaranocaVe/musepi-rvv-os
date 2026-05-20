#!/usr/bin/env bash
set -euo pipefail

: "${UBOOT_K1_SRC:?}"
: "${UBOOT_K1_OUT:?}"
: "${UBOOT_K1_DEFCONFIG:?}"
: "${UBOOT_K1_ENV_FILE:?}"

jobs="$(nproc)"

make -C "${UBOOT_K1_SRC}" O="${UBOOT_K1_OUT}" \
  CROSS_COMPILE=riscv64-linux-gnu- \
  HOSTCC=gcc \
  PYTHON3=python3 \
  "${UBOOT_K1_DEFCONFIG}"

"${UBOOT_K1_SRC}/scripts/config" --file "${UBOOT_K1_OUT}/.config" \
  --enable USE_DEFAULT_ENV_FILE \
  --set-str DEFAULT_ENV_FILE "${UBOOT_K1_ENV_FILE}"

make -C "${UBOOT_K1_SRC}" O="${UBOOT_K1_OUT}" \
  CROSS_COMPILE=riscv64-linux-gnu- \
  HOSTCC=gcc \
  PYTHON3=python3 \
  olddefconfig

make -C "${UBOOT_K1_SRC}" O="${UBOOT_K1_OUT}" \
  CROSS_COMPILE=riscv64-linux-gnu- \
  HOSTCC=gcc \
  PYTHON3=python3 \
  -j"${jobs}" all
