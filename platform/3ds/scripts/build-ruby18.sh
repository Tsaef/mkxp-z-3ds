#!/usr/bin/env bash
# Cross-compile Ruby 1.8.7-p374 en bibliothèque statique pour la 3DS.
# Pokémon Z (et beaucoup de fangames Essentials) tournent sur un mkxp-z lié à
# Ruby 1.8.7 : syntaxe et comportements 1.8 (when x:, "abc"[0] == 97...).
# Produit : $WORK/install/lib/libruby18-static.a, libruby18-ext.a, include/
set -euo pipefail
: "${DEVKITPRO:?DEVKITPRO non défini}"
: "${DEVKITARM:?DEVKITARM non défini}"

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mkdir -p "${1:-$HERE/../build/ruby18}" && cd "${1:-$HERE/../build/ruby18}" && pwd)"
SRC="$WORK/src"
BUILD="$WORK/build"
INSTALL="$WORK/install"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"

[ -d "$SRC/.git" ] || git clone --depth 1 --branch v1_8_7_374 https://github.com/ruby/ruby "$SRC"
[ -x "$SRC/configure" ] || (cd "$SRC" && autoconf)

# Mémoire limitée (~86 Mo de tas) : Ruby 1.8 agrandit sa réserve d'objets par
# blocs 1,8 fois plus grands à chaque fois (des dizaines de Mo d'un coup vers la
# fin). On plafonne les blocs à 32768 objets (~640 Ko) et on déclenche le
# ramasse-miettes plus souvent (tous les 4 Mo alloués au lieu de 8).
if ! grep -q MKXP3DS_HEAP_CAP "$SRC/gc.c"; then
  sed -i 's|^    if (heap_slots <= 0) heap_slots = HEAP_MIN_SLOTS;|&\n    if (heap_slots > 32768) heap_slots = 32768; /* MKXP3DS_HEAP_CAP */|' "$SRC/gc.c"
  sed -i 's|^#define GC_MALLOC_LIMIT 8000000|#define GC_MALLOC_LIMIT 4000000|' "$SRC/gc.c"
  grep -q MKXP3DS_HEAP_CAP "$SRC/gc.c" || { echo "patch gc.c impossible" >&2; exit 1; }
fi

# Marshal.load depuis un fichier (gros fichiers de données lus sans tout charger
# en mémoire) : lecture octet par octet en C (rb_io_getc) plutôt qu'un appel de
# méthode Ruby "getc" par octet.
if ! grep -q MKXP3DS_FAST_GETC "$SRC/marshal.c"; then
  sed -i 's|^static ID s_getc, s_read, s_write, s_binmode;|&\nVALUE rb_io_getc _((VALUE)); /* MKXP3DS_FAST_GETC */|' "$SRC/marshal.c"
  sed -i 's|^\tVALUE v = rb_funcall2(src, s_getc, 0, 0);|\tVALUE v = TYPE(src) == T_FILE ? rb_io_getc(src) : rb_funcall2(src, s_getc, 0, 0);|' "$SRC/marshal.c"
  grep -q 'T_FILE ? rb_io_getc' "$SRC/marshal.c" || { echo "patch marshal.c impossible" >&2; exit 1; }
fi

ARCH="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft"
# Code C des années 2000 : GCC 14+ refuse par défaut les déclarations implicites.
CFLAGS_3DS="$ARCH -O2 -g -std=gnu89 -fpermissive -fno-strict-aliasing -mword-relocations \
 -ffunction-sections -fdata-sections -D__3DS__ -I$DEVKITPRO/libctru/include \
 -include $HERE/../ruby-3ds/ruby_3ds_compat.h -I$HERE/../ruby-3ds/include \
 -Wno-implicit-function-declaration -Wno-implicit-int -Wno-int-conversion \
 -Wno-incompatible-pointer-types -Wno-return-mismatch"
LDFLAGS_3DS="$ARCH -specs=3dsx.specs -L$DEVKITPRO/libctru/lib"

mkdir -p "$BUILD" && cd "$BUILD"
if [ ! -f Makefile ]; then
  "$SRC/configure" \
    --build="$(gcc -dumpmachine)" --host=arm-none-eabi --target=arm-none-eabi \
    --prefix=/ruby --disable-shared --disable-pthread --with-static-linked-ext \
    --disable-install-doc \
    CC=arm-none-eabi-gcc AR=arm-none-eabi-gcc-ar RANLIB=arm-none-eabi-gcc-ranlib \
    CFLAGS="$CFLAGS_3DS" LDFLAGS="$LDFLAGS_3DS" LIBS="-lctru -lm" \
    rb_cv_stack_grow_dir=-1 rb_cv_binary_elf=no rb_cv_negative_time_t=yes \
    ac_cv_func_getpgrp_void=yes ac_cv_func_setpgrp_void=yes \
    ac_cv_func_fork=no ac_cv_func_vfork=no ac_cv_func_dlopen=no ac_cv_lib_dl_dlopen=no \
    ac_cv_func_memcmp_working=yes ac_cv_func_getcontext=no ac_cv_func_setcontext=no \
    ac_cv_func_sigaltstack=no ac_cv_func_waitpid=yes ac_cv_func_wait4=no \
    2>&1 | tee "$WORK/configure.log"
fi

make -k -j"$(nproc)" libruby-static.a 2>&1 | tee "$WORK/make.log"
test "${PIPESTATUS[0]}" -eq 0

# Extension zlib (Scripts.rxdata) compilée à part, Init_zlib appelé par l'appli.
arm-none-eabi-gcc $CFLAGS_3DS -I. -I"$SRC" -I"$DEVKITPRO/portlibs/3ds/include" \
  -c "$SRC/ext/zlib/zlib.c" -o zlib18.o 2>&1 | tee -a "$WORK/make.log"
rm -f libruby18-ext.a && arm-none-eabi-gcc-ar rcs libruby18-ext.a zlib18.o

mkdir -p "$INSTALL/lib" "$INSTALL/include"
cp libruby-static.a "$INSTALL/lib/libruby18-static.a"
cp libruby18-ext.a "$INSTALL/lib/"
cp "$SRC"/*.h config.h "$INSTALL/include/"
echo ">> Ruby 1.8.7 3DS installé dans $INSTALL"
