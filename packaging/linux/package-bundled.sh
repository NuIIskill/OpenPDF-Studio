#!/usr/bin/env bash
# Builds the DEB and the contents of the AppImage, both with their own Qt.
# Runs inside the container of the Containerfile; package-linux.sh starts it.
#
#   1. $BUILD_DIR/packages/openpdf-studio_<version>_amd64.deb
#   2. $BUILD_DIR/AppDir
set -euo pipefail

BUILD_DIR="$1"
QT=/opt/qt
APPDIR="$BUILD_DIR/AppDir"
# Qt finds its plugins next to the directory its libraries are in.
OWN="$APPDIR/usr/lib/openpdf-studio"
LIB="$OWN/lib"

cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD_DIR" -j "${JOBS:-$(nproc)}"

rm -rf "$APPDIR" "$BUILD_DIR/packages"
DESTDIR="$APPDIR" cmake --install "$BUILD_DIR" --strip
patchelf --set-rpath '$ORIGIN/../lib/openpdf-studio:$ORIGIN/../lib/openpdf-studio/lib' \
    "$APPDIR/usr/bin/OpenPDFStudio"

# Loaded at runtime, so no dependency names them.
PLUGINS=(
    platforms/lib{qwayland,qxcb,qoffscreen}.so
    wayland-shell-integration/libxdg-shell.so
    wayland-decoration-client/lib{adwaita,bradient}.so
    wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
    xcbglintegrations/libqxcb-{egl,glx}-integration.so
    platforminputcontexts/lib{compose,ibus}platforminputcontextplugin.so
    platformthemes/lib{qgtk3,qxdgdesktopportal}.so
    printsupport/libcupsprintersupport.so
    multimedia/libffmpegmediaplugin.so
    networkinformation/lib{qglib,qnetworkmanager}.so
    tls/lib{qcertonly,qopenssl}backend.so
)
for plugin in "${PLUGINS[@]}" $(cd "$QT/plugins" && echo imageformats/*.so); do
    install -D "$QT/plugins/$plugin" "$OWN/plugins/$plugin"
done

ship() {  # name
    local dir
    for dir in "$QT/lib" /usr/local/lib /usr/lib/x86_64-linux-gnu /usr/lib/x86_64-linux-gnu/pulseaudio; do
        [ -e "$dir/$1" ] || continue
        install -D "$dir/$1" "$LIB/$1"
        [ "$dir" = "$QT/lib" ] || patchelf --set-rpath '$ORIGIN' "$LIB/$1"
        return
    done
    echo "ERROR: $1 not found" >&2
    exit 1
}

# Ships what the packaged files need, and what that needs in turn, except the
# libraries $1 says the system has.
complete() {
    local name found=1
    while [ "$found" = 1 ]; do
        found=0
        for name in $(find "$APPDIR/usr/bin" "$OWN" -type f -exec objdump -p {} + | awk '/NEEDED/ { print $2 }' | sort -u); do
            if [ -e "$LIB/$name" ] || [ -e "$OWN/$name" ] || "$1" "$name"; then continue; fi
            ship "$name"
            found=1
        done
    done
}

# The DEB names the distribution's packages as dependencies and ships only what
# they lack or carry in other versions; Debian's libjpeg has another soname.
in_distribution() { [ -e "/usr/lib/x86_64-linux-gnu/$1" ] && [[ "$1" != libjpeg.* ]]; }
complete in_distribution
(cd "$BUILD_DIR" && cpack -G DEB -B "$PWD/packages" \
    -D CPACK_INSTALL_CMAKE_PROJECTS= -D "CPACK_INSTALLED_DIRECTORIES=$PWD/AppDir;/")

# The AppImage cannot ask for packages. It leaves to the system what every
# desktop has and what has to fit the system's drivers and services.
on_every_desktop() {
    [[ "$1" =~ ^(ld-linux-x86-64|lib(c|m|dl|rt|pthread|resolv|stdc\+\+|gcc_s|GL|GLX|EGL|GLdispatch|drm|X11|X11-xcb|Xext|Xrandr|xcb|xcb-(randr|render|shm|sync|xfixes)|wayland-client|fontconfig|freetype|z|zstd|brotlidec|brotlicommon|(glib|gobject|gio)-2\.0|dbus-1|systemd|cups|gnutls|p11-kit|gssapi_krb5))\.so ]]
}
rm "$OWN/plugins/platformthemes/libqgtk3.so"
# Qt loads OpenSSL at runtime and only takes the version it was built with.
ship libssl.so.3
ship libcrypto.so.3
complete on_every_desktop

cat > "$APPDIR/AppRun" <<'END'
#!/bin/sh
exec "$(dirname "$(readlink -f "$0")")/usr/bin/OpenPDFStudio" "$@"
END
chmod +x "$APPDIR/AppRun"
ln -s usr/share/applications/openpdf-studio.desktop "$APPDIR/openpdf-studio.desktop"
ln -s usr/share/icons/hicolor/256x256/apps/openpdf-studio.png "$APPDIR/openpdf-studio.png"
ln -s openpdf-studio.png "$APPDIR/.DirIcon"
