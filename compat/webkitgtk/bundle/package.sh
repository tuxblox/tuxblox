#!/bin/bash
# TuxBlox - Linux Compatibility Layer for the Roblox Engine
# Copyright (C) 2026 TuxBlox Developers
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

set -euo pipefail
source "$(dirname "$0")/versions.env"

PREFIX=/opt/tuxblox-webview
# Must match kGlvndSoftwareVendor in the two loaders.
GLVND_SW_VENDOR=tuxbloxsw
cd "$PREFIX"

gmp_dynsyms="$(nm -D "$PREFIX/lib/libgmp.so")"
if [[ "$gmp_dynsyms" != *__gmpn_cpuvec* ]]; then
    echo "ERROR: the libgmp about to be packaged exports no __gmpn_cpuvec, so it is not a" >&2
    echo "       fat build and will SIGILL on CPUs older than this builder. Refusing to package." >&2
    exit 1
fi

mkdir -p libexec/gdk-pixbuf-tools
cp -a bin/gdk-pixbuf-query-loaders libexec/gdk-pixbuf-tools/

cp -a bin/webview2loader-host libexec/

echo ":: Renaming the bundle's Mesa vendor driver to $GLVND_SW_VENDOR"
# A shared libEGL_mesa.so.0 lets this llvmpipe copy shadow the host driver by RPATH.
renamed=0
for api in EGL GLX; do
    real=lib/x86_64-linux-gnu/lib${api}_mesa.so.0.0.0
    [ -f "$real" ] || continue
    mv -f "$real" "lib/x86_64-linux-gnu/lib${api}_${GLVND_SW_VENDOR}.so.0.0.0"
    rm -f lib/x86_64-linux-gnu/lib${api}_mesa.so lib/x86_64-linux-gnu/lib${api}_mesa.so.0
    ln -s "lib${api}_${GLVND_SW_VENDOR}.so.0.0.0" \
          "lib/x86_64-linux-gnu/lib${api}_${GLVND_SW_VENDOR}.so.0"
    renamed=$((renamed + 1))
done

if [ "$renamed" -eq 0 ]; then
    echo "!! Mesa installed no libEGL_mesa.so.0.0.0 to rename, so this bundle has no" >&2
    echo "!! GL of its own and nothing would draw web pages with the graphics-card" >&2
    echo "!! setting off. Check Mesa's meson configuration." >&2
    exit 1
fi

if [ ! -e share/glvnd/egl_vendor.d/50_mesa.json ]; then
    echo "!! Mesa installed no glvnd vendor description at" >&2
    echo "!! share/glvnd/egl_vendor.d/50_mesa.json, so the renamed driver is" >&2
    echo "!! unreachable. Check Mesa's meson configuration." >&2
    exit 1
fi
# Not 50_mesa.json: glvnd keeps one file per name, so a host copy would hide it.
sed -i "s/libEGL_mesa\.so\.0/libEGL_${GLVND_SW_VENDOR}.so.0/" \
    share/glvnd/egl_vendor.d/50_mesa.json
mv -f share/glvnd/egl_vendor.d/50_mesa.json \
   "share/glvnd/egl_vendor.d/99_${GLVND_SW_VENDOR}.json"
grep -q "libEGL_${GLVND_SW_VENDOR}.so.0" \
    "share/glvnd/egl_vendor.d/99_${GLVND_SW_VENDOR}.json"

echo ":: Dropping the build-prefix cachedir from etc/fonts/fonts.conf"
if [ -f etc/fonts/fonts.conf ]; then
    sed -i "\|<cachedir>$PREFIX/var/cache/fontconfig</cachedir>|d" etc/fonts/fonts.conf
    if grep -q "$PREFIX" etc/fonts/fonts.conf; then
        echo "ERROR: etc/fonts/fonts.conf still references the build prefix $PREFIX" >&2
        exit 1
    fi
fi

echo ":: Rewriting RPATH/RUNPATH on every ELF file in the packaged tree"
find lib libexec etc share -type f \
    -not -path 'libexec/installed-tests/*' -not -path 'share/installed-tests/*' \
    -print0 2>/dev/null | while IFS= read -r -d '' f; do
    magic=$(head -c4 "$f" 2>/dev/null | od -An -tx1 | tr -d ' \n')
    [ "$magic" = "7f454c46" ] || continue

    patchelf --print-rpath "$f" >/dev/null 2>&1 || continue

    while IFS= read -r needed; do
        case "$needed" in
            "$PREFIX"/*)
                patchelf --replace-needed "$needed" "$(basename "$needed")" "$f"
                ;;
        esac
    done < <(patchelf --print-needed "$f" 2>/dev/null)

    dir=$(dirname "$f")
    depth=$(python3 -c "import sys; d=sys.argv[1]; print(0 if d=='.' else len(d.split('/')))" "$dir")
    up=""
    for ((i = 0; i < depth; i++)); do up="../$up"; done
    strip --strip-unneeded "$f"

    patchelf --force-rpath --set-rpath "\$ORIGIN:\$ORIGIN/${up}lib:\$ORIGIN/${up}lib/x86_64-linux-gnu" "$f"

done

mkdir -p /out
tar -cJf "/out/webkitgtk-${WEBKITGTK_VERSION}-x86_64.tar.xz" \
    --sort=name --mtime="@${SOURCE_DATE_EPOCH:?build.sh passes the commit date}" \
    --owner=0 --group=0 --numeric-owner \
    --exclude='libexec/installed-tests' --exclude='share/installed-tests' \
    --exclude='*.a' --exclude='*.pc' \
    --exclude='share/locale' --exclude='share/man' --exclude='share/info' \
    --exclude='share/doc' --exclude='share/gtk-doc' --exclude='share/gir-1.0' \
    --exclude='lib/libtiffxx.so*' --exclude='lib/libgnutlsxx.so*' \
    --exclude='lib/libturbojpeg.so*' --exclude='lib/libexslt.so*' \
    --exclude='lib/libicuio.so*' --exclude='lib/libicutest.so*' --exclude='lib/libicutu.so*' \
    --exclude='lib/x86_64-linux-gnu/cairo' \
    --exclude='lib/x86_64-linux-gnu/libgirepository-2.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgthread-2.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libharfbuzz-cairo.so*' \
    --exclude='lib/x86_64-linux-gnu/libharfbuzz-gobject.so*' \
    --exclude='lib/x86_64-linux-gnu/libharfbuzz-gpu.so*' \
    --exclude='lib/x86_64-linux-gnu/libharfbuzz-raster.so*' \
    --exclude='lib/x86_64-linux-gnu/libharfbuzz-vector.so*' \
    --exclude='lib/x86_64-linux-gnu/libgstbadaudio-1.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgstcheck-1.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgstplay-1.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgstplayer-1.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgsttranscoder-1.0.so*' \
    --exclude='lib/x86_64-linux-gnu/libgstwebrtc-1.0.so*' \
    --exclude='*.la' --exclude='lib/cmake' --exclude='lib/icu' \
    --exclude='share/aclocal' --exclude='share/pkgconfig' --exclude='share/cmake' \
    --exclude='share/bash-completion' --exclude='share/zsh' --exclude='share/gettext' \
    --exclude='share/gdb' --exclude='share/thumbnailers' \
    --exclude='share/wayland' --exclude='share/wayland-protocols' \
    --exclude='lib/python3.9' --exclude='share/xcb' \
    --exclude='share/common-lisp' --exclude='libexec/xkbcommon' \
    --exclude='share/glib-2.0/codegen' --exclude='share/glib-2.0/dtds' \
    --exclude='share/glib-2.0/gdb' --exclude='share/glib-2.0/gettext' \
    --exclude='share/glib-2.0/valgrind' \
    --exclude='share/gtk-4.0/emoji' --exclude='share/gtk-4.0/valgrind' \
    --exclude='share/gtk-4.0/gtk4builder.rng' \
    --transform 's,^,webkitgtk/,S' \
    lib libexec etc share

python3 /build-scripts/check-archive.py --epoch "$SOURCE_DATE_EPOCH" \
    "/out/webkitgtk-${WEBKITGTK_VERSION}-x86_64.tar.xz"

echo ":: Wrote /out/webkitgtk-${WEBKITGTK_VERSION}-x86_64.tar.xz"
