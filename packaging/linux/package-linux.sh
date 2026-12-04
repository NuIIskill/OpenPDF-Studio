#!/usr/bin/env bash
# Packages OpenPDF Studio for Linux distributions:
#   1. dist/openpdf-studio-<version>-<arch>.rpm   (Fedora/RHEL/openSUSE)
#   2. dist/openpdf-studio_<version>_<arch>.deb   (Debian/Ubuntu)
#
# Requires: rpmbuild (rpm-build), dpkg-deb (dpkg), cpack (cmake)
# The AppImage is built separately: ./build.sh --appimage
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-pkg}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
JOBS="${JOBS:-$(nproc)}"
DIST_DIR="$ROOT/dist"

VERSION="$(tr -d '[:space:]' < "$ROOT/version.txt")"
[[ -n "$VERSION" ]] || { echo "ERROR: cannot read the version from version.txt"; exit 1; }
echo "==> OpenPDF Studio $VERSION (linux packages)"

# ── Which generators are available? ──────────────────────────────────────────
GENERATORS=()
command -v rpmbuild >/dev/null 2>&1 && GENERATORS+=("RPM") \
    || echo "==> WARN: rpmbuild is missing, skipping the RPM (dnf install rpm-build)"
command -v dpkg-deb >/dev/null 2>&1 && GENERATORS+=("DEB") \
    || echo "==> WARN: dpkg-deb is missing, skipping the DEB (dnf install dpkg)"
[[ ${#GENERATORS[@]} -gt 0 ]] || { echo "ERROR: neither rpmbuild nor dpkg-deb found"; exit 1; }

# ── Build with /usr prefix (a directory of its own, leaves build/ alone) ─────
echo "==> Configuring ($BUILD_TYPE) → $BUILD_DIR/"
cmake -S "$ROOT" -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DCMAKE_INSTALL_PREFIX=/usr \
    "$@"

echo "==> Building with $JOBS job(s)…"
cmake --build "$BUILD_DIR" -j "$JOBS"

# ── Package ──────────────────────────────────────────────────────────────────
mkdir -p "$DIST_DIR"
IFS=';' GEN_LIST="${GENERATORS[*]}"; unset IFS
echo "==> cpack -G ${GEN_LIST}"
(cd "$BUILD_DIR" && cpack -G "$GEN_LIST" -B "$BUILD_DIR/packages")

shopt -s nullglob
for f in "$BUILD_DIR"/packages/*.rpm "$BUILD_DIR"/packages/*.deb; do
    mv -f "$f" "$DIST_DIR/"
    echo "==> $(basename "$f")  ($(du -h "$DIST_DIR/$(basename "$f")" | cut -f1))"
done
shopt -u nullglob

echo
echo "Done. Artifacts in dist/"
