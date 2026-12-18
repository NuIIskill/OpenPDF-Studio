#!/usr/bin/env bash
# Builds Tesseract and Leptonica for the text recognition as static libraries
# into .toolchain/ocr/<abi>. Neither project offers them for Android.
#
#   scripts/build-ocr.sh x86_64|arm64-v8a
set -euo pipefail

LEPTONICA=1.87.0
LEPTONICA_SHA256="c73363397f96eb1295602bf44d708a994ad42046c791bf03ea0505d829bdb6a7"
TESSERACT=5.5.5                    # same as the desktop
TESSERACT_SHA256="b02cf6f37cfc95be5bf7e4b2d39e51997b1ac41f7beb4e2bd16777bb67561c79"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/.toolchain"
NDK="${ANDROID_NDK_ROOT:-$TC/sdk/ndk/30.0.16248370}"
ABI="$1"
OUT="$TC/ocr/$ABI"

# The fast models the desktop's packages carry, see OcrLanguages::sha256.
language() {  # code sha256
    local file="$ROOT/android/assets/tessdata/$1.traineddata"
    [ -f "$file" ] && return 0
    mkdir -p "${file%/*}"
    cp "/usr/share/tesseract/tessdata/$1.traineddata" "$file"
    echo "$2  $file" | sha256sum -c - >/dev/null || { rm "$file"; echo "ERROR: checksum of $1" >&2; exit 1; }
}
language deu 19d219bbb6672c869d20a9636c6816a81eb9a71796cb93ebe0cb1530e2cdb22d
language eng 7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2
language fra ced037562e8c80c13122dece28dd477d399af80911a28791a66a63ac1e3445ca

[ -f "$OUT/lib/libtesseract.a" ] && exit 0

fetch() {  # url sha256 name -> sources in $TC/ocr/src/<name>
    local file="$TC/dl/$3.tar.gz" dir="$TC/ocr/src/$3"
    [ -f "$file" ] || { curl -fsSL --retry 3 -o "$file.part" "$1"; mv "$file.part" "$file"; }
    echo "$2  $file" | sha256sum -c - >/dev/null || { echo "ERROR: checksum of $file" >&2; exit 1; }
    [ -f "$dir/CMakeLists.txt" ] || { mkdir -p "$dir" && tar xzf "$file" -C "$dir" --strip-components=1; }
}

build() {  # name options...
    local name="$1"; shift
    local dir="$ROOT/build/ocr-$ABI/$name"
    cmake -S "$TC/ocr/src/$name" -B "$dir" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_shared \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$OUT" -DCMAKE_FIND_ROOT_PATH="$OUT" \
        -DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections" \
        -DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections -fvisibility=hidden" \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF "$@"
    cmake --build "$dir"
    cmake --install "$dir"
}

fetch "https://github.com/DanBloomberg/leptonica/releases/download/$LEPTONICA/leptonica-$LEPTONICA.tar.gz" \
      "$LEPTONICA_SHA256" "leptonica-$LEPTONICA"
fetch "https://github.com/tesseract-ocr/tesseract/archive/refs/tags/$TESSERACT.tar.gz" \
      "$TESSERACT_SHA256" "tesseract-$TESSERACT"
# Wants a library of its own to tell old 32-bit ARM processors apart, which are not built for.
sed -i '/^if(ANDROID)$/,/^endif()$/d' "$TC/ocr/src/tesseract-$TESSERACT/CMakeLists.txt"

# The app hands over pixels, so no picture format is needed. The models are for
# the LSTM engine only, so the old engine stays out as well.
build "leptonica-$LEPTONICA" -DENABLE_ZLIB=OFF -DENABLE_PNG=OFF -DENABLE_GIF=OFF -DENABLE_JPEG=OFF \
    -DENABLE_TIFF=OFF -DENABLE_WEBP=OFF -DENABLE_OPENJPEG=OFF
build "tesseract-$TESSERACT" -DLeptonica_DIR="$OUT/lib/cmake/leptonica" -DLEPT_TIFF_RESULT=1 -DBUILD_TRAINING_TOOLS=OFF \
    -DDISABLED_LEGACY_ENGINE=ON -DGRAPHICS_DISABLED=ON -DDISABLE_TIFF=ON -DDISABLE_ARCHIVE=ON \
    -DDISABLE_CURL=ON -DINSTALL_CONFIGS=OFF -DENABLE_CCACHE=OFF -DENABLE_PRECOMPILED_HEADERS=OFF
