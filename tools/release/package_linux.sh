#!/bin/bash
# xbased's Linux release: an AppImage of the executable, its fonts, mods and shader presets,
# the docs and licenses, in dist/xbased-<version>-<arch>.AppImage.
#   tools/release/package_linux.sh [build dir] [out dir] [version]
# The arch is the host's (uname -m: x86_64 or aarch64), or override with $ARCH.
# appimagetool is fetched once into the out dir (or taken from $APPIMAGETOOL).
set -euo pipefail
REPO=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=${1:-$REPO/../build/linux}
OUT=${2:-$REPO/../dist}
VERSION=${3:-$(sed -n 's/^set(XBASED_VERSION \([0-9.]*\))$/\1/p' "$REPO/native/cmake/app_win.cmake")}   # the build's own
ARCH=${ARCH:-$(uname -m)}
APPDIR=$OUT/xbased.AppDir
mkdir -p "$OUT"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
         "$APPDIR/usr/share/doc/xbased"

# the program finds its fonts and mods beside itself
install -m 755 "$BUILD/xbased" "$APPDIR/usr/bin/xbased"
strip --strip-debug "$APPDIR/usr/bin/xbased" 2>/dev/null || true
cp -r "$REPO/native/app/ui/fonts" "$APPDIR/usr/bin/fonts"
cp -r "$REPO/mods" "$APPDIR/usr/bin/mods"
cp -r "$REPO/cheats" "$APPDIR/usr/bin/cheats"
# the shader presets and librashader, which runs them (the build's copy, from
# tools/fetch_deps.sh: hw/xbox/hle/vk/slang.c loads it from beside the program)
cp -r "$REPO/shaders" "$APPDIR/usr/bin/shaders"
[ -f "$BUILD/librashader.so" ] || { echo "no librashader.so in the build (tools/fetch_deps.sh, then build again)"; exit 1; }
install -m 755 "$BUILD/librashader.so" "$APPDIR/usr/bin/librashader.so"
mv "$APPDIR/usr/bin/mods/README.md" "$APPDIR/usr/share/doc/xbased/MODS.md"   # how to add patches
cp "$REPO/README.md" "$REPO/COPYING" "$REPO/LICENSE" "$APPDIR/usr/share/doc/xbased/"
cp -r "$REPO/licenses" "$APPDIR/usr/share/doc/xbased/licenses"

cat > "$APPDIR/usr/share/applications/xbased.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=xbased
GenericName=Xbox Emulator
Comment=Original Xbox emulator for Windows and Linux, developed by crazyriddler
Exec=xbased %f
Icon=xbased
Terminal=false
Categories=Game;Emulator;
Keywords=xbox;emulator;
X-AppImage-Version=$VERSION
EOF
cp "$REPO/native/app/win/icon256.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/xbased.png"
ln -s usr/share/applications/xbased.desktop "$APPDIR/xbased.desktop"
ln -s usr/share/icons/hicolor/256x256/apps/xbased.png "$APPDIR/xbased.png"
ln -s xbased.png "$APPDIR/.DirIcon"

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
# settings, saves and states live in ~/.local/share/xbased (the image is read-only)
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/xbased" "$@"
EOF
chmod 755 "$APPDIR/AppRun"

curl_retry() { local n=5; while ! curl -fL --retry 3 --retry-delay 5 "$@"; do n=$((n-1)); [ $n -gt 0 ] || return 1; sleep 15; done; }
TOOL=${APPIMAGETOOL:-$OUT/appimagetool-$ARCH.AppImage}
if [ ! -x "$TOOL" ]; then
  curl_retry -o "$TOOL" "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-$ARCH.AppImage"
  chmod 755 "$TOOL"
fi
RUNTIME=${APPIMAGE_RUNTIME:-$OUT/runtime-$ARCH}
if [ ! -s "$RUNTIME" ]; then
  curl_retry -o "$RUNTIME" "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-$ARCH"
fi
IMG=$OUT/xbased-$VERSION-$ARCH.AppImage
rm -f "$IMG"
# extract-and-run: no FUSE needed where it's built
ARCH=$ARCH "$TOOL" --appimage-extract-and-run --no-appstream --runtime-file "$RUNTIME" "$APPDIR" "$IMG"
ls -la "$IMG"
