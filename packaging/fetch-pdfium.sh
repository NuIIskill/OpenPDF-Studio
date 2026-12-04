#!/usr/bin/env bash
# Fetches the prebuilt PDFium libraries for Linux and Windows into
# third_party/pdfium/ (git-ignored).
#
# PDFium is what is also inside Qt6::Pdf, here without the Qt wrapper and in
# the same version for both platforms.
#
# Deliberately WITHOUT V8: form JavaScript is not needed, and the variant
# without V8 is many times smaller.
#
#   packaging/fetch-pdfium.sh           # fetches what is missing
#   packaging/fetch-pdfium.sh --force   # downloads again in any case
#
# Version and checksums are pinned. For a product that is shipped, a foreign
# binary is a supply-chain decision: not "the latest" but exactly this one,
# verifiable. When the version is raised the checksums have to follow,
# otherwise the script stops, and that is intended.
set -euo pipefail

PDFIUM_RELEASE="chromium/8009"     # PDFium 153.0.8009.0
PDFIUM_SHA256_LINUX="be513e8021a5bf8eb2116e00d78c3bacb82c5a02b3785156ae14fe5e33084385"
PDFIUM_SHA256_WIN="c78a8cd51b48abafcb266d868e401afefda1d189aa01ebbe743dc1d144e06031"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/third_party/pdfium"
CACHE="$ROOT/third_party/.cache"
BASE="https://github.com/bblanchon/pdfium-binaries/releases/download/${PDFIUM_RELEASE//\//%2F}"

FORCE=0
[ "${1:-}" = "--force" ] && FORCE=1

fetch_one() {
    local asset="$1" sha="$2" target="$3"

    if [ "$FORCE" = 0 ] && [ -f "$DEST/$target/PDFiumConfig.cmake" ]; then
        echo "==> $target is already there"
        return 0
    fi

    local tarball="$CACHE/${asset}.tgz"
    if [ ! -f "$tarball" ]; then
        echo "==> Downloading ${asset}…"
        curl -fsSL --retry 3 -o "$tarball.part" "${BASE}/${asset}.tgz"
        mv "$tarball.part" "$tarball"
    fi

    echo "${sha}  ${tarball}" | sha256sum -c - >/dev/null || {
        echo "ERROR: checksum of ${asset} does not match." >&2
        echo "  Either the release was replaced or the download is broken." >&2
        echo "  Check the file and delete it: rm $tarball" >&2
        exit 1
    }

    rm -rf "${DEST:?}/$target"
    mkdir -p "$DEST/$target"
    tar xzf "$tarball" -C "$DEST/$target"
    echo "    → $DEST/$target"
}

mkdir -p "$CACHE"
fetch_one pdfium-linux-x64 "$PDFIUM_SHA256_LINUX" linux-x64
fetch_one pdfium-win-x64   "$PDFIUM_SHA256_WIN"   win-x64

echo "==> PDFium $(sed -n 's/^MAJOR=//p' "$DEST/linux-x64/VERSION").$(sed -n 's/^BUILD=//p' "$DEST/linux-x64/VERSION") ready"
echo "    Licence texts for delivery: $DEST/<platform>/licenses/"
