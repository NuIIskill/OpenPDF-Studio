#!/usr/bin/env bash
# Cross-compile OpenPDF Studio for Windows x86_64
# Uses the mingw-w64 + Qt6-for-Windows toolchain installed on this system.
#
# Install dependencies (Fedora):
#   sudo dnf install mingw64-filesystem mingw64-qt6-qtbase mingw64-qt6-qtsvg \
#                    mingw64-qt6-qtimageformats
#
# OCR needs mingw64-tesseract plus the language data, which is taken from the
# host's tesseract-langpack-deu, -eng and -fra.
#
# Qt Multimedia is not needed for Windows: the media module plays through
# DirectShow with MFPlay behind it, both part of Windows itself.
#
# These dependencies do NOT come from the Fedora packages and have to be
# obtained once. PDFium is required; without the other two whole functions
# are missing:
#
#   packaging/fetch-pdfium.sh                  PDF display, text and saving
#   packaging/windows/build-qpdf-mingw.sh      PDF export with options, organizer
#   packaging/windows/build-ffmpeg-mingw.sh    video Windows cannot read (AC3 sound)
#
# Poppler and Qt6::Pdf are not needed: both platforms run on PDFium.
set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build-win}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
JOBS="${JOBS:-$(nproc)}"

# ── Toolchain detection (in priority order) ───────────────────────────────────
TOOLCHAIN_FILE="${TOOLCHAIN_FILE:-}"

if [[ -z "$TOOLCHAIN_FILE" ]]; then
    # 1. System mingw64 Qt6 toolchain (Fedora mingw64-qt6-* packages)
    CANDIDATES=(
        "/usr/x86_64-w64-mingw32/sys-root/mingw/lib/cmake/Qt6/qt.toolchain.cmake"
        "/usr/share/mingw/toolchain-mingw64.cmake"
    )
    for f in "${CANDIDATES[@]}"; do
        if [[ -f "$f" ]]; then
            TOOLCHAIN_FILE="$f"
            echo "==> Using toolchain: $f"
            break
        fi
    done
fi

if [[ -z "$TOOLCHAIN_FILE" ]]; then
    echo "ERROR: No Windows cross-compile toolchain found."
    echo "  On Fedora:  sudo dnf install mingw64-qt6-qtbase-devel"
    echo "  On Ubuntu:  sudo apt install qt6-base-dev (then set TOOLCHAIN_FILE=)"
    echo "  Custom:     TOOLCHAIN_FILE=/path/to/toolchain.cmake ./build-win.sh"
    exit 1
fi

# ── Cross-built dependencies ─────────────────────────────────────────────────
# Fedora ships no mingw64-qpdf. Without qpdf the Windows build lacks the PDF
# export with options and the organizer's vector save, both entirely, not
# merely in part.
QPDF_PREFIX="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/third_party/mingw64"
MINGW_SYSROOT="${MINGW_SYSROOT:-/usr/x86_64-w64-mingw32/sys-root/mingw}"
if [[ -f "${QPDF_PREFIX}/lib/cmake/qpdf/qpdfConfig.cmake" ]]; then
    echo "==> qpdf: ${QPDF_PREFIX}"
    # Neither CMAKE_PREFIX_PATH nor CMAKE_FIND_ROOT_PATH helps here: the
    # mingw toolchain sets CMAKE_FIND_ROOT_PATH_MODE_PACKAGE to ONLY (so
    # find_package() only searches below CMAKE_FIND_ROOT_PATH) and then
    # overwrites that path with a plain SET(), which also beats a -D from the
    # command line. A <Package>_DIR set directly is used unchanged.
    PREFIX_ARGS=(-Dqpdf_DIR="${QPDF_PREFIX}/lib/cmake/qpdf")
else
    echo "==> qpdf: not built. PDF export and the organizer's vector save are missing."
    echo "    Build with: packaging/windows/build-qpdf-mingw.sh"
    PREFIX_ARGS=()
fi

echo "==> Configuring (${BUILD_TYPE}) → ${BUILD_DIR}/"
cmake -S . -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}" \
    "${PREFIX_ARGS[@]:+${PREFIX_ARGS[@]}}" \
    "${@}"

echo "==> Building with ${JOBS} job(s)…"
cmake --build "${BUILD_DIR}" -j "${JOBS}"

# ── Deploy: copy runtime DLLs so the .exe is self-contained ──────────────────
QT_BIN="/usr/x86_64-w64-mingw32/sys-root/mingw/bin"
PLUGIN_DIR="/usr/x86_64-w64-mingw32/sys-root/mingw/lib/qt6/plugins"

if [[ -d "$QT_BIN" ]]; then
    echo "==> Deploying runtime DLLs → ${BUILD_DIR}/"

    # Runtime DLLs, worked out instead of listed.
    #
    # This used to be a hand-kept list, and a hand-kept list is wrong the
    # moment a dependency changes: the portable build shipped without
    # libjpeg-62.dll because nobody noticed that an image plugin had pulled it
    # in. The closure below walks the import table of the exe, of every DLL it
    # already carries and of every plugin, and copies whatever of that lives in
    # the sysroot. What is not in the sysroot is a Windows system DLL and stays
    # where it is.
    #
    # Runs after the plugins are in place, see deploy_dependencies below.
    deploy_dependencies() {
        local objdump=x86_64-w64-mingw32-objdump
        command -v "$objdump" >/dev/null || { echo "  WARNING: no $objdump"; return; }

        local -A seen=()
        local queue=() added=0
        mapfile -t queue < <(find "${BUILD_DIR}" -maxdepth 2 \
                                  \( -name '*.exe' -o -name '*.dll' \) -print)

        while [[ ${#queue[@]} -gt 0 ]]; do
            local file="${queue[0]}"; queue=("${queue[@]:1}")
            local key; key="$(basename "$file" | tr '[:upper:]' '[:lower:]')"
            [[ -n "${seen[$key]:-}" ]] && continue
            seen[$key]=1

            local dep
            while read -r dep; do
                [[ -z "$dep" ]] && continue
                local low; low="$(echo "$dep" | tr '[:upper:]' '[:lower:]')"
                [[ -n "${seen[$low]:-}" ]] && continue
                [[ -f "${BUILD_DIR}/${dep}" ]] && continue
                if [[ -f "${QT_BIN}/${dep}" ]]; then
                    cp "${QT_BIN}/${dep}" "${BUILD_DIR}/"
                    queue+=("${BUILD_DIR}/${dep}")
                    added=$((added + 1))
                fi
            done < <("$objdump" -p "$file" 2>/dev/null \
                     | sed -n 's/^\s*DLL Name:\s*//p')
        done
        echo "  Dependencies: ${added} DLL(s) added from the sysroot"
    }

    # PDFium comes as a prebuilt binary (packaging/fetch-pdfium.sh) and also
    # lies outside the sysroot.
    PDFIUM_BIN="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/third_party/pdfium/win-x64/bin"
    if [[ -f "${PDFIUM_BIN}/pdfium.dll" ]]; then
        cp "${PDFIUM_BIN}/pdfium.dll" "${BUILD_DIR}/"
        echo "  pdfium: pdfium.dll deployed"
    fi

    # qpdf is not in the Qt sysroot but in the project-local prefix.
    if [[ -d "${QPDF_PREFIX}/bin" ]]; then
        cp "${QPDF_PREFIX}"/bin/qpdf*.dll "${BUILD_DIR}/" 2>/dev/null && \
            echo "  qpdf: $(basename "$(ls "${QPDF_PREFIX}"/bin/qpdf*.dll | head -1)") deployed"
    fi

    # ffmpeg.exe sits next to the program, where MediaConvert looks first.
    if [[ -f "${QPDF_PREFIX}/bin/ffmpeg.exe" ]]; then
        cp "${QPDF_PREFIX}/bin/ffmpeg.exe" "${BUILD_DIR}/"
        echo "  ffmpeg: ffmpeg.exe deployed"
    else
        echo "  ffmpeg: not built, video Windows cannot decode is not converted"
        echo "    Build with: packaging/windows/build-ffmpeg-mingw.sh"
    fi

    # Platform plugin
    if [[ -d "${PLUGIN_DIR}/platforms" ]]; then
        mkdir -p "${BUILD_DIR}/platforms"
        cp "${PLUGIN_DIR}/platforms/qwindows.dll" "${BUILD_DIR}/platforms/" 2>/dev/null || true
    fi

    # Image format plugins (JPEG, GIF, ICO, SVG; TIFF and WebP from qtimageformats)
    if [[ -d "${PLUGIN_DIR}/imageformats" ]]; then
        mkdir -p "${BUILD_DIR}/imageformats"
        cp "${PLUGIN_DIR}/imageformats/"*.dll "${BUILD_DIR}/imageformats/" 2>/dev/null || true
    fi
    for plugin in qtiff qwebp; do
        [[ -f "${PLUGIN_DIR}/imageformats/${plugin}.dll" ]] \
            || echo "WARNING: ${plugin}.dll missing, image import will reject it (dnf install mingw64-qt6-qtimageformats)" >&2
    done

    # Icon engine for SVG icons
    if [[ -d "${PLUGIN_DIR}/iconengines" ]]; then
        mkdir -p "${BUILD_DIR}/iconengines"
        cp "${PLUGIN_DIR}/iconengines/"*.dll "${BUILD_DIR}/iconengines/" 2>/dev/null || true
    fi

    # Windows style plugin
    if [[ -d "${PLUGIN_DIR}/styles" ]]; then
        mkdir -p "${BUILD_DIR}/styles"
        cp "${PLUGIN_DIR}/styles/"*.dll "${BUILD_DIR}/styles/" 2>/dev/null || true
    fi

    # TLS backend: without the plugin every https request fails, and the
    # update check is the only connection the program opens. Schannel only: it
    # uses Windows' own certificate store and needs no shipped CA list. The
    # OpenSSL backend would stay unloaded without libssl-3-x64.dll anyway.
    # (libcrypto-3-x64.dll above is independent of that: Qt6Network.dll imports
    # it statically, without it the .exe does not start at all.)
    if [[ -d "${PLUGIN_DIR}/tls" ]]; then
        mkdir -p "${BUILD_DIR}/tls"
        cp "${PLUGIN_DIR}/tls/qschannelbackend.dll" "${BUILD_DIR}/tls/" 2>/dev/null || true
    fi

    # Reports whether there is a network at all.
    if [[ -d "${PLUGIN_DIR}/networkinformation" ]]; then
        mkdir -p "${BUILD_DIR}/networkinformation"
        cp "${PLUGIN_DIR}/networkinformation/"*.dll "${BUILD_DIR}/networkinformation/" 2>/dev/null || true
    fi

    # OCR language data, read from share/tessdata next to the .exe
    # (OcrEngine). The files are the same on every platform.
    if x86_64-w64-mingw32-objdump -p "${BUILD_DIR}/OpenPDFStudio.exe" 2>/dev/null \
            | grep -i 'DLL Name: libtesseract' >/dev/null; then
        TESSDATA_SRC="${TESSDATA_SRC:-/usr/share/tesseract/tessdata}"
        mkdir -p "${BUILD_DIR}/share/tessdata"
        for lang in deu eng fra; do
            if [[ -f "${TESSDATA_SRC}/${lang}.traineddata" ]]; then
                cp "${TESSDATA_SRC}/${lang}.traineddata" "${BUILD_DIR}/share/tessdata/"
            else
                echo "  WARNING: ${lang}.traineddata is missing (sudo dnf install tesseract-langpack-${lang})"
            fi
        done
        echo "  tesseract: $(ls "${BUILD_DIR}/share/tessdata" | tr '\n' ' ')"
    fi

    # ── fontconfig config (fixes fontconfig init crash on Windows) ──────────
    # The cross-compiled libfontconfig-1.dll has Linux paths hardcoded; deploy
    # the proper Windows-aware fonts.conf so it can find Windows system fonts.
    FC_ETC="/usr/x86_64-w64-mingw32/sys-root/mingw/etc/fonts"
    FC_SHARE="/usr/x86_64-w64-mingw32/sys-root/mingw/share/fontconfig"
    if [[ -f "${FC_ETC}/fonts.conf" ]]; then
        mkdir -p "${BUILD_DIR}/etc/fonts/conf.d"
        cp "${FC_ETC}/fonts.conf" "${BUILD_DIR}/etc/fonts/"
        [[ -d "${FC_ETC}/conf.d" ]] && cp -ru "${FC_ETC}/conf.d/." "${BUILD_DIR}/etc/fonts/conf.d/"
        echo "  fontconfig: fonts.conf deployed"
    fi
    if [[ -d "${FC_SHARE}/conf.avail" ]]; then
        mkdir -p "${BUILD_DIR}/share/fontconfig"
        cp -ru "${FC_SHARE}/." "${BUILD_DIR}/share/fontconfig/"
        echo "  fontconfig: conf.avail deployed"
    fi

    # After a Qt update the DLLs an earlier run copied would otherwise stay
    # next to an exe built against the new ones.
    for dll in "${BUILD_DIR}"/*.dll; do
        if [[ -f "${QT_BIN}/${dll##*/}" ]]; then
            cp "${QT_BIN}/${dll##*/}" "${BUILD_DIR}/"
        fi
    done

    # Last, so the closure sees the plugins as well.
    deploy_dependencies

    echo "==> Deploy complete."
else
    echo "==> WARN: Qt bin dir not found at ${QT_BIN}, skipping DLL deploy."
fi

echo "==> Done: ${BUILD_DIR}/OpenPDFStudio.exe"
