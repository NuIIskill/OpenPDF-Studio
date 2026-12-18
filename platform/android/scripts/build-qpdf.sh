#!/usr/bin/env bash
# Builds qpdf (protection, bookmarks, form fields, PDF/A) as a static library
# into .toolchain/qpdf/<abi>. The project offers none for Android.
#
#   scripts/build-qpdf.sh x86_64|arm64-v8a
set -euo pipefail

QPDF=12.4.2
QPDF_SHA256="8a58af5b6141319287c1883bec8bd1bd545b7567b7fc5e6ce5d25a1c85f36397"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/.toolchain"
NDK="${ANDROID_NDK_ROOT:-$TC/sdk/ndk/30.0.16248370}"
ABI="$1"
OUT="$TC/qpdf/$ABI"
SRC="$TC/qpdf/src/qpdf-$QPDF"
FILE="$TC/dl/qpdf-$QPDF.tar.gz"

[ -f "$OUT/lib/libqpdf.a" ] && exit 0

[ -f "$FILE" ] || {
    curl -fsSL --retry 3 -o "$FILE.part" "https://github.com/qpdf/qpdf/releases/download/v$QPDF/qpdf-$QPDF.tar.gz"
    mv "$FILE.part" "$FILE"
}
echo "$QPDF_SHA256  $FILE" | sha256sum -c - >/dev/null || { echo "ERROR: checksum of $FILE" >&2; exit 1; }
[ -f "$SRC/CMakeLists.txt" ] || { mkdir -p "$SRC" && tar xzf "$FILE" -C "$SRC" --strip-components=1; }

# libjpeg is the one Qt brings along, zlib the one of Android.
QT="$TC/qt/6.12.1/android_${ABI//-/_}"
case "$ABI" in arm64-v8a) TRIPLE=aarch64-linux-android ;; *) TRIPLE=x86_64-linux-android ;; esac
SYSROOT="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr"

# Otherwise it takes zlib and libjpeg of this computer.
export PKG_CONFIG_LIBDIR=/nonexistent
cmake -S "$SRC" -B "$ROOT/build/qpdf-$ABI" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_shared \
    -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_INSTALL_PREFIX="$OUT" \
    -DCMAKE_CXX_FLAGS="-fPIC -ffunction-sections -fdata-sections -fvisibility=hidden" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON \
    -DUSE_IMPLICIT_CRYPTO=OFF -DREQUIRE_CRYPTO_NATIVE=ON -DBUILD_DOC=OFF \
    -DZLIB_H_PATH="$SYSROOT/include" -DZLIB_LIB_PATH="$SYSROOT/lib/$TRIPLE/28/libz.so" \
    -DLIBJPEG_H_PATH="$QT/include/QtJpeg" -DLIBJPEG_LIB_PATH="$QT/lib/libQt6BundledLibjpeg_$ABI.a"
cmake --build "$ROOT/build/qpdf-$ABI" --target libqpdf
cmake --install "$ROOT/build/qpdf-$ABI" --component lib
cmake --install "$ROOT/build/qpdf-$ABI" --component dev
