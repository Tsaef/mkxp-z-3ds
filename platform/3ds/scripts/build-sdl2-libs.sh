#!/usr/bin/env bash
# Compile SDL2_image (backend stb : PNG/JPG sans dépendance) et SDL2_ttf (FreeType de
# devkitPro) en statique pour la 3DS, contre le SDL2 de scripts/build-sdl2.sh.
# Usage : platform/3ds/scripts/build-sdl2-libs.sh <prefix_sdl2>
set -euo pipefail
: "${DEVKITPRO:?DEVKITPRO non défini}"

SDL2_PREFIX="$(cd "${1:?prefix SDL2 requis}" && pwd)"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mkdir -p "$HERE/../build/sdl2-libs" && cd "$HERE/../build/sdl2-libs" && pwd)"

build() { # nom tag repo options...
  local name=$1 tag=$2 repo=$3; shift 3
  [ -d "$WORK/$name/.git" ] || git clone --depth 1 --branch "$tag" "$repo" "$WORK/$name"
  cmake -S "$WORK/$name" -B "$WORK/$name-build" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$SDL2_PREFIX" \
    -DCMAKE_PREFIX_PATH="$SDL2_PREFIX" \
    -DSDL2_DIR="$SDL2_PREFIX/lib/cmake/SDL2" \
    -DBUILD_SHARED_LIBS=OFF "$@" 2>&1 | tee "$WORK/$name-cmake.log"
  cmake --build "$WORK/$name-build" -j"$(nproc)" 2>&1 | tee "$WORK/$name-make.log"
  cmake --install "$WORK/$name-build"
}

build SDL_image release-2.8.2 https://github.com/libsdl-org/SDL_image \
  -DSDL2IMAGE_BACKEND_STB=ON -DSDL2IMAGE_VENDORED=OFF -DSDL2IMAGE_SAMPLES=OFF -DSDL2IMAGE_TESTS=OFF \
  -DSDL2IMAGE_DEPS_SHARED=OFF -DSDL2IMAGE_PNG=ON -DSDL2IMAGE_JPG=ON \
  -DSDL2IMAGE_AVIF=OFF -DSDL2IMAGE_JXL=OFF -DSDL2IMAGE_TIF=OFF -DSDL2IMAGE_WEBP=OFF

build SDL_ttf release-2.22.0 https://github.com/libsdl-org/SDL_ttf \
  -DSDL2TTF_VENDORED=OFF -DSDL2TTF_HARFBUZZ=OFF -DSDL2TTF_SAMPLES=OFF -DSDL2TTF_INSTALL=ON \
  -DFREETYPE_INCLUDE_DIRS="$DEVKITPRO/portlibs/3ds/include/freetype2" \
  -DFREETYPE_LIBRARY="$DEVKITPRO/portlibs/3ds/lib/libfreetype.a"

echo ">> SDL2_image + SDL2_ttf installés dans $SDL2_PREFIX"
