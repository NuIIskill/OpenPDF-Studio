#!/usr/bin/env bash
# Package OpenPDF Studio for Windows:
#   1. dist/OpenPDF-Studio-<version>-win64-portable.zip   (portable, unpack and run)
#   2. dist/OpenPDF-Studio-<version>-Setup.exe            (installer with uninstaller)
#
# Requires:
#   - build-win/ with a finished cross build (./build-win.sh), built automatically otherwise
#   - makensis:  native package (dnf install mingw32-nsis)  OR
#                the NSIS Windows distribution in ~/.cache/openpdf-studio/nsis/makensis.exe (via Wine),
#                downloaded automatically when needed
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-win}"
DIST_DIR="$ROOT/dist"
NSIS_VERSION="3.11"
NSIS_CACHE="${NSIS_CACHE:-$HOME/.cache/openpdf-studio/nsis-$NSIS_VERSION}"

VERSION="$(tr -d '[:space:]' < "$ROOT/version.txt")"
[[ -n "$VERSION" ]] || { echo "ERROR: cannot read the version from version.txt"; exit 1; }
echo "==> OpenPDF Studio $VERSION (win64)"

# ── 0. Make sure there is a build ─────────────────────────────────────────────
if [[ ! -f "$BUILD_DIR/OpenPDFStudio.exe" ]]; then
    echo "==> No Windows build found, starting ./build-win.sh"
    (cd "$ROOT" && ./build-win.sh)
fi

# ── 1. Staging: runtime files only, no CMake artifacts ────────────────────────
STAGE="$DIST_DIR/stage-win64"
APP_DIR="$STAGE/OpenPDF Studio"
rm -rf "$STAGE"
mkdir -p "$APP_DIR"

cp "$BUILD_DIR/OpenPDFStudio.exe" "$APP_DIR/"
cp "$BUILD_DIR"/*.dll "$APP_DIR/"
[[ -f "$BUILD_DIR/ffmpeg.exe" ]] && cp "$BUILD_DIR/ffmpeg.exe" "$APP_DIR/"
for d in platforms imageformats iconengines styles tls networkinformation etc share; do
    [[ -d "$BUILD_DIR/$d" ]] && cp -r "$BUILD_DIR/$d" "$APP_DIR/"
done
# LICENSE is only the overview and refers to LICENSES/. Both are shipped,
# otherwise the installer shows a licence whose full texts are missing. In the
# installation folder, not in the start menu: licence texts are there to look
# things up, not to be clicked.
cp "$ROOT/LICENSE" "$APP_DIR/LICENSE.txt"
cp -r "$ROOT/LICENSES" "$APP_DIR/"

# PDFium (BSD-3-Clause) is the only backend, so there is one build and one
# licensing situation, and no flags depend on it.
NSIS_LICENSE_FLAGS=()

# GPLv3 §6 requires the corresponding source. For the binary packages the
# reference to the public repository together with the commit is enough, so
# that "corresponding" actually holds.
COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo "unknown")"
{
    echo "OpenPDF Studio $VERSION (win64)"
    echo
    echo "Source code:"
    echo "  https://github.com/NuIIskill/OpenPDF-Studio"
    echo "  commit $COMMIT"
    echo
    echo "License: GPL-3.0-only OR LicenseRef-OpenPDF-Commercial"
    echo "See LICENSE.txt and LICENSES\\."
} > "$APP_DIR/SOURCE.txt"

# Portable mode is a file, not a setting: when config.ini lies next to the
# .exe, the program saves there and not in the user profile. Only in the ZIP:
# in the installation folder it would not be writable and so have no effect.
cat > "$APP_DIR/config.ini" <<'INI'
; OpenPDF Studio: portable configuration
;
; As long as this file sits next to OpenPDFStudio.exe, the program keeps all
; its settings here instead of in the user profile.
;
; Note: the program rewrites this file when it quits. These comment lines
; disappear in the process.
INI

SIZE="$(du -sh "$APP_DIR" | cut -f1)"
echo "==> Staging: $APP_DIR ($SIZE)"

# A missing or outdated DLL only shows when Windows loads the program, so
# nothing is built from a staging whose imports do not all resolve.
echo "==> Checking imports"
python3 "$ROOT/packaging/windows/check-imports.py" "$APP_DIR" \
        /usr/x86_64-w64-mingw32/sys-root/mingw/bin \
        "$ROOT/third_party/mingw64/bin" "$ROOT/third_party/pdfium/win-x64/bin" \
    || { echo "ERROR: this package would not start on Windows, no ZIP or setup built"; exit 1; }

# ── 2. Portable ZIP ───────────────────────────────────────────────────────────
PORTABLE_ZIP="$DIST_DIR/OpenPDF-Studio-$VERSION-win64-portable.zip"
rm -f "$PORTABLE_ZIP"
(cd "$STAGE" && zip -qr9 "$PORTABLE_ZIP" "OpenPDF Studio")
echo "==> Portable: $PORTABLE_ZIP ($(du -h "$PORTABLE_ZIP" | cut -f1))"

# ── 3. Setup.exe via NSIS ─────────────────────────────────────────────────────
# From here on NSIS builds from the same staging, without the portable config.ini.
rm -f "$APP_DIR/config.ini"

SETUP_EXE="$DIST_DIR/OpenPDF-Studio-$VERSION-Setup.exe"
NSI="$ROOT/packaging/windows/installer.nsi"

run_makensis() {
    if command -v makensis >/dev/null 2>&1; then
        echo "==> makensis (native)"
        makensis -V2 \
            ${NSIS_LICENSE_FLAGS[@]+"${NSIS_LICENSE_FLAGS[@]}"} \
            -DAPP_VERSION="$VERSION" \
            -DSTAGE_DIR="$APP_DIR" \
            -DOUT_FILE="$SETUP_EXE" \
            "$NSI"
        return
    fi

    # Fallback: the Windows NSIS under Wine
    if [[ ! -f "$NSIS_CACHE/makensis.exe" ]]; then
        echo "==> Downloading NSIS $NSIS_VERSION (Windows distribution) …"
        mkdir -p "$NSIS_CACHE"
        TMP_ZIP="$(mktemp --suffix=.zip)"
        curl -fL --retry 3 -o "$TMP_ZIP" \
            "https://downloads.sourceforge.net/project/nsis/NSIS%203/$NSIS_VERSION/nsis-$NSIS_VERSION.zip"
        unzip -q -o "$TMP_ZIP" -d "$NSIS_CACHE.tmp"
        mv "$NSIS_CACHE.tmp/nsis-$NSIS_VERSION"/* "$NSIS_CACHE/"
        rm -rf "$NSIS_CACHE.tmp" "$TMP_ZIP"
    fi

    command -v wine >/dev/null 2>&1 || {
        echo "ERROR: neither makensis nor wine found."
        echo "  Native:  sudo dnf install mingw32-nsis"
        exit 1
    }

    echo "==> makensis.exe under Wine"
    WINEDEBUG=-all wine "$NSIS_CACHE/makensis.exe" -V2 \
        ${NSIS_LICENSE_FLAGS[@]+"${NSIS_LICENSE_FLAGS[@]}"} \
        -DAPP_VERSION="$VERSION" \
        -DSTAGE_DIR="$(winepath -w "$APP_DIR")" \
        -DOUT_FILE="$(winepath -w "$SETUP_EXE")" \
        "$(winepath -w "$NSI")"
}

rm -f "$SETUP_EXE"
run_makensis
echo "==> Setup:    $SETUP_EXE ($(du -h "$SETUP_EXE" | cut -f1))"

echo
echo "Done. Artifacts in dist/:"
echo "  • $(basename "$PORTABLE_ZIP")  (unpack, run OpenPDFStudio.exe)"
echo "  • $(basename "$SETUP_EXE")  (installer with uninstaller)"
echo
echo "Silent rollout:  $(basename "$SETUP_EXE") /S [/KEY=XXXX-XXXX]"
echo "  /KEY stores the business key machine-wide (HKLM\\Software\\OpenPDFStudio\\BusinessLicense)."
