#!/usr/bin/env bash
# Cross-builds qpdf for Windows x86_64 (mingw-w64) and installs it into a
# project-local prefix that build-win.sh then finds.
#
# Fedora ships no mingw64-qpdf. Without this script HAVE_QPDF is not set in the
# Windows build, and two functions are missing there entirely: the PDF export
# with options (pdfExportAvailable() is false) and the page organizer's vector
# save, which falls back to a 150 dpi raster.
#
#   packaging/windows/build-qpdf-mingw.sh          # builds when not present
#   packaging/windows/build-qpdf-mingw.sh --force  # rebuilds in any case
#
# The version is matched to the one Fedora ships, so that the Linux and the
# Windows build do not differ in their qpdf version.
set -euo pipefail

QPDF_VERSION="12.3.2"
QPDF_SHA256="6cba2f9f2cd887d905faeb99e0e51a307b217920d1bbf3e9cfbb2e8178a2deda"
QPDF_URL="https://github.com/qpdf/qpdf/releases/download/v${QPDF_VERSION}/qpdf-${QPDF_VERSION}.tar.gz"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PREFIX="${QPDF_MINGW_PREFIX:-$ROOT/third_party/mingw64}"
CACHE="$ROOT/third_party/.cache"
TOOLCHAIN="${TOOLCHAIN_FILE:-/usr/share/mingw/toolchain-mingw64.cmake}"
SYSROOT="/usr/x86_64-w64-mingw32/sys-root/mingw"
# qpdf looks for zlib and libjpeg through pkg-config. The host's pkg-config
# answers with /usr/include and /usr/lib64 (the Linux headers), and the build
# then stops in <cstdint> because MinGW defines uintptr_t differently from
# glibc. The root CMakeLists.txt warns about the same trap.
export PKG_CONFIG_LIBDIR="$SYSROOT/lib/pkgconfig:$SYSROOT/share/pkgconfig"
JOBS="${JOBS:-$(nproc)}"

FORCE=0
[ "${1:-}" = "--force" ] && FORCE=1

if [ "$FORCE" = 0 ] && [ -f "$PREFIX/lib/libqpdf.a" ]; then
    echo "==> qpdf is already in $PREFIX (--force rebuilds)"
    exit 0
fi

[ -f "$TOOLCHAIN" ] || {
    echo "ERROR: toolchain file not found: $TOOLCHAIN" >&2
    echo "  On Fedora: sudo dnf install mingw64-filesystem" >&2
    exit 1
}

mkdir -p "$CACHE"
TARBALL="$CACHE/qpdf-${QPDF_VERSION}.tar.gz"

if [ ! -f "$TARBALL" ]; then
    echo "==> Downloading qpdf ${QPDF_VERSION}…"
    curl -fsSL --retry 3 -o "$TARBALL.part" "$QPDF_URL"
    mv "$TARBALL.part" "$TARBALL"
fi

echo "==> Verifying checksum…"
echo "${QPDF_SHA256}  ${TARBALL}" | sha256sum -c - >/dev/null || {
    echo "ERROR: checksum does not match. Delete the file and download again:" >&2
    echo "  rm $TARBALL" >&2
    exit 1
}

SRC="$CACHE/qpdf-${QPDF_VERSION}"
rm -rf "$SRC"
tar xzf "$TARBALL" -C "$CACHE"

BUILD="$CACHE/build-qpdf-mingw"
rm -rf "$BUILD"

echo "==> Configuring…"
# Native crypto instead of OpenSSL: qpdf brings everything encrypted PDFs
# need, and that saves a DLL in the delivery.
# Static libraries off: only the DLL is shipped.
cmake -S "$SRC" -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DPKG_CONFIG_EXECUTABLE=/usr/bin/x86_64-w64-mingw32-pkg-config \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SHARED_LIBS=ON \
    -DBUILD_STATIC_LIBS=OFF \
    -DBUILD_DOC=OFF \
    -DUSE_IMPLICIT_CRYPTO=OFF \
    -DREQUIRE_CRYPTO_NATIVE=ON

# The library only. OpenPDF Studio does not need the command-line tools, and
# they are also what causes trouble in a cross build: qpdf looks for CRT_glob.o
# with a hard-wired "gcc" (the host compiler), and another target bundles GCC
# runtime DLLs from a directory that does not exist here.
echo "==> Building libqpdf with ${JOBS} job(s)…"
cmake --build "$BUILD" --target libqpdf -j "$JOBS"

# The lib component's install rule copies a directory that only the CLI
# branch, which is not built, fills. Created empty, otherwise the installation
# stops there.
mkdir -p "$BUILD/qpdf/extra-dlls"

echo "==> Installing into $PREFIX…"
cmake --install "$BUILD" --component lib
cmake --install "$BUILD" --component dev

# qpdf installs the library with "TYPE LIBRARY". On Windows, however, the DLL
# is a RUNTIME artifact and the import library an ARCHIVE one, so both drop
# out of the installation. The exported CMake target then points at two files
# that are not there. They are put in place by hand, exactly where
# libqpdfTargets-release.cmake expects them.
DLL="$(ls "$BUILD"/libqpdf/qpdf*.dll 2>/dev/null | head -1)"
IMPLIB="$(ls "$BUILD"/libqpdf/libqpdf.a 2>/dev/null | head -1)"
[ -n "$DLL" ]    || { echo "ERROR: no qpdf DLL found in the build" >&2; exit 1; }
[ -n "$IMPLIB" ] || { echo "ERROR: no import library found" >&2; exit 1; }
install -Dm755 "$DLL"    "$PREFIX/bin/$(basename "$DLL")"
install -Dm644 "$IMPLIB" "$PREFIX/lib/$(basename "$IMPLIB")"

echo "==> Done:"
ls -1 "$PREFIX"/bin/*.dll "$PREFIX"/lib/libqpdf* "$PREFIX"/lib/cmake/qpdf/qpdfConfig.cmake 2>/dev/null | sed 's/^/    /'
