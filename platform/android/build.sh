#!/usr/bin/env bash
# Builds the debug APK into dist/.
#
#   ./build.sh                  # x86_64, for the emulator
#   ./build.sh arm64            # arm64-v8a, for phones and tablets
#   ./build.sh all              # both, as two APKs
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TC="$ROOT/.toolchain"
QT_VERSION=6.12.1
export JAVA_HOME="$TC/jdk"
export ANDROID_SDK_ROOT="$TC/sdk" ANDROID_HOME="$TC/sdk"
export ANDROID_NDK_ROOT="$TC/sdk/ndk/30.0.16248370"
export ANDROID_USER_HOME="$TC/android-home" GRADLE_USER_HOME="$TC/gradle-home"

"$ROOT/scripts/fetch-tools.sh"
[ -d "$ANDROID_NDK_ROOT" ] || "$ROOT/scripts/fetch-sdk.sh"

build_one() {  # qt-abi android-abi pdfium
    local dir="$ROOT/build/android-$2"
    "$ROOT/scripts/build-ocr.sh" "$2"
    "$ROOT/scripts/build-qpdf.sh" "$2"
    "$TC/qt/$QT_VERSION/android_$1/bin/qt-cmake" -S "$ROOT" -B "$dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS_DEBUG="-O2 -g1" -DCMAKE_C_FLAGS_DEBUG="-O2 -g1" \
        -DQT_HOST_PATH=/usr -DQT_HOST_PATH_CMAKE_DIR=/usr/lib64/cmake \
        -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" -DANDROID_NDK_ROOT="$ANDROID_NDK_ROOT" \
        -DQT_NO_GLOBAL_APK_TARGET_PART_OF_ALL=ON \
        -DPDFium_DIR="$TC/pdfium/android-$3" -Dqpdf_DIR="$TC/qpdf/$2/lib/cmake/qpdf" \
        -DLeptonica_DIR="$TC/ocr/$2/lib/cmake/leptonica" -DTesseract_DIR="$TC/ocr/$2/lib/cmake/tesseract"
    # Packed from scratch: an APK that is only updated keeps gaps and grows.
    rm -f "$dir/android-build/OpenPDFStudio.apk"
    find "$dir" -path '*outputs/apk*' -name '*.apk' -delete
    cmake --build "$dir" --target apk
    mkdir -p "$ROOT/dist"
    cp "$dir/android-build/OpenPDFStudio.apk" "$ROOT/dist/OpenPDF-Studio-$(cat "$ROOT/../../version.txt")-$2-debug.apk"
}

case "${1:-x86_64}" in
    x86_64) build_one x86_64 x86_64 x64 ;;
    arm64)  build_one arm64_v8a arm64-v8a arm64 ;;
    all)    build_one x86_64 x86_64 x64; build_one arm64_v8a arm64-v8a arm64 ;;
    *)      echo "usage: $0 [x86_64|arm64|all]" >&2; exit 1 ;;
esac
ls -la "$ROOT/dist"
