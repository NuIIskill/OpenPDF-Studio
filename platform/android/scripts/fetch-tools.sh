#!/usr/bin/env bash
# Fetches everything the build needs that is not bound to Google's SDK terms:
# JDK, Gradle, Qt for Android and PDFium, all into .toolchain/.
set -euo pipefail

QT_VERSION=6.12.1
QT_TAG=6121
ABIS=(x86_64 arm64_v8a)
GRADLE_VERSION=9.5.1
PDFIUM_RELEASE="chromium/8009"     # PDFium 153.0.8009.0, same as the desktop
PDFIUM_SHA256_X64="d1068eca5710d77653d453fa7d922dbba8e97b9d1d5dc06ce02aa0d8d599c20a"
PDFIUM_SHA256_ARM64="eebf9df88c68a080efd379058651596c96043117dfdbe71ec0d03c953ae7e805"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/.toolchain"
DL="$TC/dl"
mkdir -p "$DL"

fetch() {  # url target
    [ -f "$2" ] && return 0
    curl -fsSL --retry 3 -o "$2.part" "$1"
    mv "$2.part" "$2"
}
check() {  # sha256 file
    echo "$1  $2" | sha256sum -c - >/dev/null || { echo "ERROR: checksum of $2" >&2; exit 1; }
}

# --- JDK 21 (Eclipse Temurin) ---
if [ ! -x "$TC/jdk/bin/javac" ]; then
    echo "==> JDK 21"
    read -r url sha < <(curl -fsSL 'https://api.adoptium.net/v3/assets/latest/21/hotspot?architecture=x64&image_type=jdk&os=linux&vendor=eclipse' \
        | python3 -I -c "import json,sys; p=json.load(sys.stdin)[0]['binary']['package']; print(p['link'],p['checksum'])")
    fetch "$url" "$DL/jdk21.tar.gz"
    check "$sha" "$DL/jdk21.tar.gz"
    mkdir -p "$TC/jdk" && tar xzf "$DL/jdk21.tar.gz" -C "$TC/jdk" --strip-components=1
fi

# --- Gradle ---
if [ ! -x "$TC/gradle/bin/gradle" ]; then
    echo "==> Gradle $GRADLE_VERSION"
    zip="gradle-$GRADLE_VERSION-bin.zip"
    fetch "https://services.gradle.org/distributions/$zip" "$DL/$zip"
    check "$(curl -fsSL "https://services.gradle.org/distributions/$zip.sha256")" "$DL/$zip"
    rm -rf "$TC/gradle.tmp" "$TC/gradle"
    mkdir -p "$TC/gradle.tmp" && unzip -q "$DL/$zip" -d "$TC/gradle.tmp"
    mv "$TC/gradle.tmp/gradle-$GRADLE_VERSION" "$TC/gradle" && rmdir "$TC/gradle.tmp"
fi

# --- Qt for Android (archives of the official online repository) ---
for abi in "${ABIS[@]}"; do
    [ -f "$TC/qt/$QT_VERSION/android_$abi/lib/cmake/Qt6/qt.toolchain.cmake" ] \
        && ls "$TC/qt/$QT_VERSION/android_$abi/plugins/imageformats/"*qtiff* >/dev/null 2>&1 && continue
    echo "==> Qt $QT_VERSION android_$abi"
    repo="https://download.qt.io/online/qtsdkrepository/all_os/android/qt6_${QT_TAG}/qt6_${QT_TAG}_${abi}"
    pkgdir="$repo"
    curl -fsSL "$pkgdir/Updates.xml" -o "$DL/Updates-$abi.xml"
    python3 -I - "$DL/Updates-$abi.xml" "$abi" "$QT_TAG" > "$DL/list-$abi.txt" <<'PY'
import sys, xml.etree.ElementTree as ET
root = ET.parse(sys.argv[1]).getroot()
abi, tag = sys.argv[2], sys.argv[3]
for p in root.iter('PackageUpdate'):
    name = p.findtext('Name')
    files = [f.strip() for f in (p.findtext('DownloadableArchives') or '').split(',') if f.strip()]
    # TIFF and WebP come as an add-on of their own.
    if name not in (f'qt.qt6.{tag}.android_{abi}', f'qt.qt6.{tag}.addons.qtimageformats.android_{abi}'):
        continue
    for f in files:
        if f.startswith(('qtbase', 'qtsvg', 'qtimageformats')):
            print(name, p.findtext('Version') + f)
PY
    while read -r name file; do
        fetch "$pkgdir/$name/$file" "$DL/$abi-$file"
        want="$(curl -fsSL "$pkgdir/$name/$file.sha1" | cut -d' ' -f1)"
        [ "$(sha1sum "$DL/$abi-$file" | cut -d' ' -f1)" = "$want" ] || { echo "ERROR: checksum of $file" >&2; exit 1; }
        7z x -y -o"$TC/qt/$QT_VERSION/android_$abi" "$DL/$abi-$file" >/dev/null
    done < "$DL/list-$abi.txt"
done

# --- PDFium ---
for pair in "x64 $PDFIUM_SHA256_X64" "arm64 $PDFIUM_SHA256_ARM64"; do
    read -r arch sha <<<"$pair"
    [ -f "$TC/pdfium/android-$arch/PDFiumConfig.cmake" ] && continue
    echo "==> PDFium $PDFIUM_RELEASE android-$arch"
    fetch "https://github.com/bblanchon/pdfium-binaries/releases/download/${PDFIUM_RELEASE//\//%2F}/pdfium-android-$arch.tgz" "$DL/pdfium-android-$arch.tgz"
    check "$sha" "$DL/pdfium-android-$arch.tgz"
    mkdir -p "$TC/pdfium/android-$arch" && tar xzf "$DL/pdfium-android-$arch.tgz" -C "$TC/pdfium/android-$arch"
done
echo "==> done"
