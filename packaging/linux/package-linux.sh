#!/usr/bin/env bash
# Packages OpenPDF Studio for Linux distributions:
#   1. dist/openpdf-studio-<version>-<arch>.rpm      (Fedora, built natively)
#   2. dist/openpdf-studio_<version>_<arch>.deb      (Ubuntu, Debian, Linux Mint)
#   3. dist/OpenPDF_Studio-<version>-<arch>.AppImage (everything else)
#
# The RPM links the Qt of the Fedora it is built on. DEB and AppImage are
# built in a container with an older system and bring their own Qt, see
# Containerfile and package-bundled.sh.
#
# Requires: podman; for the RPM rpmbuild (rpm-build) and cpack (cmake)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="$(realpath -m "${BUILD_DIR:-$ROOT/build-pkg}")"
BUILD_TYPE="${BUILD_TYPE:-Release}"
JOBS="${JOBS:-$(nproc)}"
TOOLS_DIR="${TOOLS_DIR:-$HOME/.local/bin}"
DIST_DIR="$(realpath -m "${DIST_DIR:-$ROOT/dist}")"
ARCH=x86_64

VERSION="$(tr -d '[:space:]' < "$ROOT/version.txt")"
[[ -n "$VERSION" ]] || { echo "ERROR: cannot read the version from version.txt"; exit 1; }
echo "==> OpenPDF Studio $VERSION (linux packages)"

command -v podman >/dev/null 2>&1 || { echo "ERROR: podman is missing (dnf install podman)"; exit 1; }
mkdir -p "$DIST_DIR" "$TOOLS_DIR"

# ── RPM, with /usr prefix (a directory of its own, leaves build/ alone) ──────
if command -v rpmbuild >/dev/null 2>&1; then
    echo "==> Configuring ($BUILD_TYPE) → $BUILD_DIR/"
    cmake -S "$ROOT" -B "$BUILD_DIR" \
        -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
        -DCMAKE_INSTALL_PREFIX=/usr \
        "$@"
    echo "==> Building with $JOBS job(s)…"
    cmake --build "$BUILD_DIR" -j "$JOBS"
    (cd "$BUILD_DIR" && cpack -G RPM -B "$BUILD_DIR/packages")
    mv -f "$BUILD_DIR"/packages/*.rpm "$DIST_DIR/"
else
    echo "==> WARN: rpmbuild is missing, skipping the RPM (dnf install rpm-build)"
fi

# ── DEB and the contents of the AppImage, in the container ───────────────────
echo "==> Container of packaging/linux/Containerfile"
podman build -t openpdf-studio-build -f "$ROOT/packaging/linux/Containerfile" "$ROOT/packaging/linux"
mkdir -p "$BUILD_DIR/bundled"
podman run --rm --network none --security-opt label=disable --env "JOBS=$JOBS" \
    -v "$ROOT":"$ROOT" -v "$BUILD_DIR/bundled":"$BUILD_DIR/bundled" -w "$ROOT" \
    openpdf-studio-build packaging/linux/package-bundled.sh "$BUILD_DIR/bundled"
mv -f "$BUILD_DIR"/bundled/packages/*.deb "$DIST_DIR/"

# ── AppImage ─────────────────────────────────────────────────────────────────
fetch_tool() {  # url file
    [ -s "$2" ] && return
    echo "==> Downloading $(basename "$2")…"
    curl -fsSL --retry 3 -o "$2.part" "$1"
    chmod +x "$2.part"
    mv "$2.part" "$2"
}
APPIMAGETOOL="$TOOLS_DIR/appimagetool-$ARCH.AppImage"
# Handed over, because appimagetool would download it on every run.
RUNTIME="$TOOLS_DIR/appimage-runtime-$ARCH"
fetch_tool "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$ARCH.AppImage" "$APPIMAGETOOL"
fetch_tool "https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-$ARCH" "$RUNTIME"
ARCH="$ARCH" "$APPIMAGETOOL" --runtime-file "$RUNTIME" "$BUILD_DIR/bundled/AppDir" \
    "$DIST_DIR/OpenPDF_Studio-$VERSION-$ARCH.AppImage"

echo
echo "Done. Artifacts in $DIST_DIR"
