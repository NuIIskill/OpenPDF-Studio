#!/usr/bin/env bash
# Makes the key every release is signed with. Keep a copy of it and its password:
# a version signed with another key does not install over this one.
#
#   scripts/make-key.sh         # asks for the password
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
KEY="${OPENPDF_KEYSTORE:-$HOME/.config/openpdf-android/release.jks}"
[ ! -e "$KEY" ] || { echo "$KEY exists already" >&2; exit 1; }
mkdir -p "$(dirname "$KEY")"
chmod 700 "$(dirname "$KEY")"
"$ROOT/.toolchain/jdk/bin/keytool" -genkeypair -keystore "$KEY" -storetype PKCS12 -alias openpdf \
    -keyalg RSA -keysize 4096 -validity 10000 -dname "CN=OpenPDF Studio"
echo "Made $KEY. Keep a copy of it and its password somewhere safe."
