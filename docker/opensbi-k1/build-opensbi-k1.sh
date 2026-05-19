#!/usr/bin/env bash
set -euo pipefail

: "${OPENSBI_K1_SRC:?}"
: "${OPENSBI_K1_OUT:?}"
: "${OPENSBI_K1_DEFCONFIG:?}"
: "${OPENSBI_K1_ITS:?}"

jobs="$(nproc)"

mkdir -p "${OPENSBI_K1_OUT}"

make -C "${OPENSBI_K1_SRC}" \
  O="${OPENSBI_K1_OUT}" \
  CROSS_COMPILE=riscv64-linux-gnu- \
  PLATFORM=generic \
  PLATFORM_DEFCONFIG="${OPENSBI_K1_DEFCONFIG}" \
  -j"${jobs}" \
  all

bin="${OPENSBI_K1_OUT}/platform/generic/firmware/fw_dynamic.bin"
if [ ! -f "${bin}" ]; then
  echo "error: fw_dynamic.bin not found at ${bin}" >&2
  exit 1
fi

# 把 fw_dynamic.bin 打包成与 SpacemiT 预编译 itb 同结构的 FIT 镜像。
its="${OPENSBI_K1_OUT}/fw_dynamic.its"
sed "s|@FW_DYNAMIC_BIN@|${bin}|g" "${OPENSBI_K1_ITS}" >"${its}"

mkimage -f "${its}" "${OPENSBI_K1_OUT}/fw_dynamic.itb"

echo "OpenSBI K1 fw_dynamic.itb: ${OPENSBI_K1_OUT}/fw_dynamic.itb"
