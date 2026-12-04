#!/usr/bin/env bash
# Cross-compile Ruby (MRI) 3.1 en bibliothèque statique pour la 3DS (devkitARM + libctru).
# Usage : platform/3ds/scripts/build-ruby.sh [dossier_de_travail]
# Produit : $WORK/install/lib/libruby-static.a (+ libenc/libtrans) et les headers.
set -euo pipefail

: "${DEVKITPRO:?DEVKITPRO non défini}"
: "${DEVKITARM:?DEVKITARM non défini}"

RUBY_TAG="${RUBY_TAG:-v3_1_3}"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mkdir -p "${1:-$HERE/../build/ruby}" && cd "${1:-$HERE/../build/ruby}" && pwd)"
SRC="$WORK/src"
BUILD="$WORK/build"
INSTALL="$WORK/install"

export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"

if [ ! -d "$SRC/.git" ]; then
  git clone --depth 1 --branch "$RUBY_TAG" https://github.com/ruby/ruby "$SRC"
fi

# Correctifs spécifiques 3DS
for p in "$HERE"/../patches/ruby/*.patch; do
  [ -e "$p" ] || continue
  if git -C "$SRC" apply --check "$p" 2>/dev/null; then
    echo ">> patch $(basename "$p")"
    git -C "$SRC" apply "$p"
  fi
done

if [ ! -x "$SRC/configure" ]; then
  (cd "$SRC" && ./autogen.sh)
fi

ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
CPPFLAGS_3DS="-D__3DS__ -I$HERE/../ruby-3ds/include -I$DEVKITPRO/libctru/include -include $HERE/../ruby-3ds/ruby_3ds_compat.h"
CFLAGS_3DS="$ARCH -std=gnu11 -O2 -g -mword-relocations -ffunction-sections -fdata-sections -fno-omit-frame-pointer"
LDFLAGS_3DS="$ARCH -specs=3dsx.specs -L$DEVKITPRO/libctru/lib"

mkdir -p "$BUILD"
cd "$BUILD"

if [ ! -f Makefile ]; then
  # Les tests "run" sont impossibles en cross : on fournit les réponses.
  "$SRC/configure" \
    --build="$(gcc -dumpmachine)" \
    --host=arm-none-eabi \
    --target=arm-none-eabi \
    --prefix=/ruby \
    --with-baseruby="$(command -v ruby)" \
    --disable-shared \
    --disable-install-doc \
    --disable-install-rdoc \
    --disable-rubygems \
    --disable-jit-support \
    --disable-dln \
    --without-gmp \
    --with-static-linked-ext \
    --with-coroutine=arm32 \
    --with-out-ext='*' \
    CC=arm-none-eabi-gcc \
    CXX=arm-none-eabi-g++ \
    AR=arm-none-eabi-gcc-ar \
    RANLIB=arm-none-eabi-gcc-ranlib \
    CPPFLAGS="$CPPFLAGS_3DS" \
    CFLAGS="$CFLAGS_3DS" \
    LDFLAGS="$LDFLAGS_3DS" \
    LIBS="-lctru -lm" \
    rb_cv_stack_grow_dir_arm=-1 \
    rb_cv_stack_grow_dir=-1 \
    rb_cv_binary_elf=no \
    ac_cv_func_dladdr=no \
    ac_cv_func_waitpid=yes \
    ac_cv_func_wait4=no \
    rb_cv_negative_time_t=yes \
    rb_cv_dynamic_alloca=yes \
    rb_cv_fork_with_pthread=no \
    ac_cv_func_fork=no \
    ac_cv_func_fork_works=no \
    ac_cv_func_vfork=no \
    ac_cv_func_vfork_works=no \
    ac_cv_func_execv=no \
    ac_cv_func_execl=no \
    ac_cv_func_execle=no \
    ac_cv_func_dlopen=no \
    ac_cv_lib_dl_dlopen=no \
    ac_cv_func_setpgrp_void=yes \
    ac_cv_func_getpgrp_void=yes \
    ac_cv_func_memcmp_working=yes \
    ac_cv_func_mmap_fixed_mapped=no \
    ac_cv_func_mmap=no \
    ac_cv_func_getcontext=no \
    ac_cv_func_setcontext=no \
    ac_cv_func_sigaltstack=no \
    ac_cv_func_qsort_r=no \
    ac_cv_func_malloc_usable_size=no \
    rb_cv_have_signbit=yes \
    2>&1 | tee "$WORK/configure.log"
fi

make -k -j"$(nproc)" V=1 libruby-static.a 2>&1 | tee "$WORK/make.log"; test "${PIPESTATUS[0]}" -eq 0

# Extensions natives compilées en statique (Init_xxx appelés par l'appli).
# zlib : nécessaire pour décompresser Data/Scripts.rxdata.
PORTLIBS="$DEVKITPRO/portlibs/3ds"
EXT_CFLAGS="$CPPFLAGS_3DS $CFLAGS_3DS -I. -I.ext/include/arm-eabi -I$SRC/include -I$PORTLIBS/include \
  -DHAVE_CRC32_COMBINE -DHAVE_ADLER32_COMBINE -DHAVE_TYPE_Z_CRC_T -DHAVE_RB_EXT_RACTOR_SAFE"
mkdir -p ext-3ds
arm-none-eabi-gcc $EXT_CFLAGS -c "$SRC/ext/zlib/zlib.c" -o ext-3ds/zlib.o
rm -f libruby-ext.a
arm-none-eabi-gcc-ar rcs libruby-ext.a ext-3ds/*.o

# Installation minimale : bibliothèques + headers
mkdir -p "$INSTALL/lib" "$INSTALL/include"
cp libruby-static.a libruby-ext.a "$INSTALL/lib/"
for a in enc/libenc.a enc/libtrans.a; do [ -f "$a" ] && cp "$a" "$INSTALL/lib/"; done
cp -r "$SRC/include/." "$INSTALL/include/"
cp -r .ext/include/. "$INSTALL/include/" 2>/dev/null || true
cp -r include/. "$INSTALL/include/" 2>/dev/null || true
echo ">> Ruby 3DS installé dans $INSTALL"
