#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
export KBUILD_BUILD_USER=nobody
export KBUILD_BUILD_HOST=android-build
COMMON_FLAGS="ARCH=arm64 O=out CC=clang CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi- LD=ld.lld AR=llvm-ar NM=llvm-nm OBJCOPY=llvm-objcopy OBJDUMP=llvm-objdump STRIP=llvm-strip"
make $COMMON_FLAGS x669c_defconfig
make -j"$(nproc)" $COMMON_FLAGS Image.gz Image dtbs
ls -lh out/arch/arm64/boot/Image.gz out/arch/arm64/boot/dts/mediatek/mt6765.dtb
