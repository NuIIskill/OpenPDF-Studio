#!/usr/bin/env bash
# Builds the APK into dist/.
#
#   ./build.sh                  # debug, x86_64, for the emulator
#   ./build.sh arm64            # debug, arm64-v8a, for phones and tablets
#   ./build.sh all              # debug, both, as two APKs
#   ./build.sh release arm64 1  # signed preview 1, key from scripts/make-key.sh
set -euo pipefail

MODE=debug PREVIEW=0
if [ "${1:-}" = release ]; then
    MODE=release; shift; PREVIEW="${2:-0}"
    KEY="${OPENPDF_KEYSTORE:-$HOME/.config/openpdf-android/release.jks}"
    [ -f "$KEY" ] || { echo "no key at $KEY, make one with scripts/make-key.sh" >&2; exit 1; }
    [ -n "${OPENPDF_KEY_PASS:-}" ] || { read -rsp "Password of $KEY: " OPENPDF_KEY_PASS; echo; }
    export QT_ANDROID_KEYSTORE_PATH="$KEY" QT_ANDROID_KEYSTORE_ALIAS="${OPENPDF_KEY_ALIAS:-openpdf}"
    export QT_ANDROID_KEYSTORE_STORE_PASS="$OPENPDF_KEY_PASS" QT_ANDROID_KEYSTORE_KEY_PASS="$OPENPDF_KEY_PASS"
fi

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
    local dir="$ROOT/build/android-$2-$MODE" type=Debug sign=OFF name
    [ "$MODE" = release ] && type=Release sign=ON
    "$ROOT/scripts/build-ocr.sh" "$2"
    "$ROOT/scripts/build-qpdf.sh" "$2"
    "$TC/qt/$QT_VERSION/android_$1/bin/qt-cmake" -S "$ROOT" -B "$dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=$type -DCMAKE_CXX_FLAGS_DEBUG="-O2 -g1" -DCMAKE_C_FLAGS_DEBUG="-O2 -g1" \
        -DQT_ANDROID_SIGN_APK=$sign -DOPENPDF_PREVIEW="$PREVIEW" \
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
    name="OpenPDF-Studio-$(cat "$ROOT/../../version.txt")"
    [ "$PREVIEW" -gt 0 ] && name="$name-preview.$PREVIEW"
    [ "$MODE" = debug ] && name="$name-debug"
    cp "$dir/android-build/OpenPDFStudio.apk" "$ROOT/dist/$name-$2.apk"
}

case "${1:-x86_64}" in
    x86_64) build_one x86_64 x86_64 x64 ;;
    arm64)  build_one arm64_v8a arm64-v8a arm64 ;;
    all)    build_one x86_64 x86_64 x64; build_one arm64_v8a arm64-v8a arm64 ;;
    *)      echo "usage: $0 [x86_64|arm64|all]" >&2; exit 1 ;;
esac
ls -la "$ROOT/dist"
