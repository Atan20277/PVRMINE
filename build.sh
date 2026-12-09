#!/usr/bin/env bash
# Build PVRMINE with either the Android NDK (cross build) or the local
# Termux/host compiler (unit tests only).
set -euo pipefail

cd "$(dirname "$0")"

MODE="${1:-host}"
BUILD_DIR="${BUILD_DIR:-build-$MODE}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"

case "$MODE" in
  host)
    cmake -S . -B "$BUILD_DIR" \
      -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DPVRMINE_BUILD_TESTS=ON
    cmake --build "$BUILD_DIR" -j "$JOBS"
    ctest --test-dir "$BUILD_DIR" --output-on-failure
    ;;
  android)
    if [[ -z "${ANDROID_NDK_HOME:-}" ]]; then
      for candidate in "$HOME/android-ndk-r27c" "$HOME/Android/Sdk/ndk/27.2.12479018" /opt/android-ndk-r27c; do
        if [[ -d "$candidate" ]]; then ANDROID_NDK_HOME="$candidate"; break; fi
      done
    fi
    if [[ -z "${ANDROID_NDK_HOME:-}" || ! -d "$ANDROID_NDK_HOME" ]]; then
      echo "Android NDK r27 not found. Set ANDROID_NDK_HOME." >&2
      exit 1
    fi
    cmake -S . -B "$BUILD_DIR" \
      -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI=arm64-v8a \
      -DANDROID_PLATFORM=android-24 \
      -DCMAKE_BUILD_TYPE=Release
    cmake --build "$BUILD_DIR" -j "$JOBS"
    echo
    echo "Built:"
    ls -l "$BUILD_DIR/libVkLayer_pvrmine.so" "$BUILD_DIR/libvulkan_pvrmine.so"
    ;;
  *)
    echo "usage: $0 [host|android]" >&2
    exit 2
    ;;
esac
