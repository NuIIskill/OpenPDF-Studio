#!/usr/bin/env bash
# Fetches Google's Android SDK, NDK and emulator into .toolchain/sdk.
# All of it is bound to https://developer.android.com/studio/terms, so this
# only runs once the person using it has accepted them:
#
#   ACCEPT_ANDROID_SDK_TERMS=yes scripts/fetch-sdk.sh
set -euo pipefail

if [ "${ACCEPT_ANDROID_SDK_TERMS:-}" != yes ]; then
    echo "Read https://developer.android.com/studio/terms first, then run" >&2
    echo "  ACCEPT_ANDROID_SDK_TERMS=yes $0" >&2
    exit 1
fi

CMDLINE_ZIP=commandlinetools-linux-17093898_latest.zip
CMDLINE_SHA1=004febf4fc1c08a429c3a8bb9811ce5b48c69652
PACKAGES=("platform-tools" "platforms;android-37.0" "build-tools;37.0.0" "ndk;30.0.16248370"
          "emulator" "system-images;android-36;google_apis;x86_64")

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TC="$ROOT/.toolchain"
SDK="$TC/sdk"
export JAVA_HOME="$TC/jdk" ANDROID_USER_HOME="$TC/android-home"
mkdir -p "$TC/dl" "$SDK" "$ANDROID_USER_HOME"

if [ ! -x "$SDK/cmdline-tools/latest/bin/sdkmanager" ]; then
    zip="$TC/dl/$CMDLINE_ZIP"
    [ -f "$zip" ] || { curl -fsSL --retry 3 -o "$zip.part" "https://dl.google.com/android/repository/$CMDLINE_ZIP"; mv "$zip.part" "$zip"; }
    echo "$CMDLINE_SHA1  $zip" | sha1sum -c - >/dev/null
    mkdir -p "$SDK/cmdline-tools"
    unzip -q "$zip" -d "$SDK/cmdline-tools"
    mv "$SDK/cmdline-tools/cmdline-tools" "$SDK/cmdline-tools/latest"
fi

SM="$SDK/cmdline-tools/latest/bin/sdkmanager"
# Stable channel only. sdkmanager asks just for the licences these packages
# need, and that must be the plain SDK licence, not a preview or add-on one.
set +o pipefail
yes | "$SM" --sdk_root="$SDK" --channel=0 "${PACKAGES[@]}" | tr '\r' '\n' | grep -v '%' || true
set -o pipefail
other="$(find "$SDK/licenses" -type f ! -name android-sdk-license 2>/dev/null || true)"
[ -z "$other" ] || { echo "ERROR: unexpected licence: $other" >&2; exit 1; }
for p in platform-tools/adb emulator/emulator build-tools/37.0.0/aapt2 ndk/30.0.16248370/build/cmake/android.toolchain.cmake; do
    [ -e "$SDK/$p" ] || { echo "ERROR: $p is missing" >&2; exit 1; }
done
echo "==> Android SDK ready"
