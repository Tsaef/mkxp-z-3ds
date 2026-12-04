#!/usr/bin/env bash
# Compile SDL2 (port N3DS officiel de SDL) en statique pour la 3DS.
# devkitPro ne fournit que SDL 1.2 ; mkxp-z a besoin de SDL2.
# Usage : platform/3ds/scripts/build-sdl2.sh [dossier_de_travail]
set -euo pipefail
: "${DEVKITPRO:?DEVKITPRO non défini}"

SDL_TAG="${SDL_TAG:-release-2.30.9}"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mkdir -p "${1:-$HERE/../build/sdl2}" && cd "${1:-$HERE/../build/sdl2}" && pwd)"

[ -d "$WORK/src/.git" ] || git clone --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL "$WORK/src"

cmake -S "$WORK/src" -B "$WORK/build" \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$WORK/install" \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF \
  2>&1 | tee "$WORK/cmake.log"
cmake --build "$WORK/build" -j"$(nproc)" 2>&1 | tee "$WORK/make.log"
cmake --install "$WORK/build"
echo ">> SDL2 3DS installé dans $WORK/install"
