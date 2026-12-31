#!/usr/bin/env bash
# Builds a self-contained gasp: the two programs plus Qt, FFmpeg, pacat and their libraries.
# Runs as root inside a throwaway Ubuntu 22.04 (a container, or the root that gasp.sh makes),
# because what is built there also runs on every newer distribution.
#   portable.sh <source directory> <output directory> <cache directory>
# The host still provides glibc, graphics drivers, fonts and PipeWire.
set -euo pipefail

SRC="${1:?source directory}"
OUT="${2:?output directory}"
CACHE="${3:?cache directory}"
QT_VERSION="${GASP_QT_VERSION:-6.8.3}"
QT="${CACHE}/qt/${QT_VERSION}/gcc_64"

# shellcheck disable=SC1091
. /etc/os-release
[[ "${ID}:${VERSION_ID}" == "ubuntu:22.04" ]] || { echo "Run this in Ubuntu 22.04." >&2; exit 1; }
export DEBIAN_FRONTEND=noninteractive
mkdir -p "${CACHE}"

echo "==> Build packages"
# Needed to fetch FFmpeg's and LAME's sources through apt, which checks their signatures.
grep -q '^deb-src' /etc/apt/sources.list || sed -n 's/^deb /deb-src /p' /etc/apt/sources.list >> /etc/apt/sources.list
apt-get update -qq
apt-get install -y -qq --no-install-recommends build-essential cmake pkg-config dpkg-dev nasm ca-certificates \
    python3-venv libpipewire-0.3-dev libsqlite3-dev libtag1-dev libmp3lame-dev libopus-dev libvorbis-dev libogg-dev \
    libspeex-dev zlib1g-dev pulseaudio-utils \
    libgl-dev libegl-dev libopengl-dev libxkbcommon-dev libxkbcommon-x11-0 libfontconfig1 libfreetype6 \
    libdbus-1-3 libglib2.0-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libx11-xcb1 libwayland-client0 \
    libwayland-cursor0 libwayland-egl1 libssl3 openssl ffmpeg dbus fonts-dejavu-core > /dev/null # the last four for the tests

if [[ ! -x "${QT}/bin/qmake" ]]; then
    echo "==> Qt ${QT_VERSION}"
    python3 -m venv "${CACHE}/aqt"
    "${CACHE}/aqt/bin/pip" install -q aqtinstall
    (cd "${CACHE}" && "${CACHE}/aqt/bin/aqt" install-qt linux desktop "${QT_VERSION}" linux_gcc_64 -O "${CACHE}/qt")
fi

# Change the name of this directory when the recipe changes, so that old caches are not reused.
FFMPEG="${CACHE}/ffmpeg-4"
if [[ ! -x "${FFMPEG}/ffmpeg" ]]; then
    echo "==> FFmpeg (audio only, LGPL)"
    mkdir -p "${FFMPEG}"
    work="$(mktemp -d)"
    (cd "${work}" && apt-get source -qq ffmpeg > /dev/null)
    # A directory holding only the static encoder libraries, so that the linker cannot choose the shared ones.
    mkdir "${work}/lame"
    cp /usr/lib/x86_64-linux-gnu/lib{mp3lame,opus,vorbis,vorbisenc,ogg,speex}.a "${work}/lame/"
    (
        cd "${work}"/ffmpeg-*/
        # No network, devices or video output.
        ./configure --disable-autodetect --disable-network --disable-doc --disable-debug --disable-avdevice \
            --disable-swscale --disable-ffplay --disable-ffprobe --enable-zlib --enable-libmp3lame --enable-libopus \
            --enable-libvorbis --enable-libspeex --pkg-config-flags=--static \
            --extra-ldflags="-L${work}/lame" --extra-libs=-lm > configure.log
        make -j "$(nproc)" ffmpeg > make.log 2>&1 || { tail -30 make.log >&2; exit 1; }
        strip ffmpeg
        cp ffmpeg COPYING.LGPLv2.1 "${FFMPEG}/"
    )
fi
# It must run with what every system has.
if ldd "${FFMPEG}/ffmpeg" | grep -vE 'linux-vdso|ld-linux|lib(c|m|z|pthread|dl|rt)\.so'; then
    echo "FFmpeg needs more than the C library and zlib." >&2
    exit 1
fi

echo "==> gasp"
BUILD="${CACHE}/build"
rm -rf "${BUILD:?}"
# Old-style RPATH, so that the libraries of our libraries are found in lib/ too.
cmake -S "${SRC}/qt" -B "${BUILD}" -DCMAKE_PREFIX_PATH="${QT}" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_SKIP_BUILD_RPATH=ON '-DCMAKE_EXE_LINKER_FLAGS=-Wl,--disable-new-dtags,-rpath,$ORIGIN/lib' > "${CACHE}/cmake.log"
cmake --build "${BUILD}" -j "$(nproc)" > "${CACHE}/build.log" 2>&1 \
    || { grep -m20 -E "error|Error" "${CACHE}/build.log" >&2; exit 1; }

# Against the libraries that are about to be shipped.
echo "==> Tests"
LD_LIBRARY_PATH="${QT}/lib" ctest --test-dir "${BUILD}" --output-on-failure

echo "==> Collecting libraries"
mkdir -p "${OUT}/lib" "${OUT}/plugins" "${OUT}/qml" "${OUT}/tools" "${OUT}/licenses"
cp "${BUILD}/gaspd" "${BUILD}/gasp" "${OUT}/"
printf '[Paths]\nPrefix=.\nLibraries=lib\nPlugins=plugins\nQmlImports=qml\n' > "${OUT}/qt.conf"
for group in platforms platformthemes platforminputcontexts xcbglintegrations egldeviceintegrations \
             wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client \
             imageformats iconengines networkinformation tls; do
    if [[ -d "${QT}/plugins/${group}" ]]; then
        cp -R "${QT}/plugins/${group}" "${OUT}/plugins/"
    fi
done
# The QML modules the console imports.
"${QT}/libexec/qmlimportscanner" -rootPath "${SRC}/qt/ui/qml" -importPath "${QT}/qml" \
    | sed -nE 's/.*"relativePath": "([^"]+)".*/\1/p' | sort -u | while read -r module; do
    if [[ -d "${QT}/qml/${module}" ]]; then
        mkdir -p "${OUT}/qml/${module}"
        cp -R "${QT}/qml/${module}/." "${OUT}/qml/${module}/"
    fi
done
rm -f "${OUT}"/plugins/platforms/libq{eglfs,linuxfb,minimalegl,vkkhrdisplay,vnc}.so
rm -rf "${OUT:?}/plugins/egldeviceintegrations"
rm -f "${OUT}/plugins/platformthemes/libqgtk3.so" # would drag in all of GTK

# Qt opens OpenSSL at run time, so ldd does not show it.
cp -L /usr/lib/x86_64-linux-gnu/lib{ssl,crypto}.so.3 "${OUT}/lib/"
cp "${FFMPEG}/ffmpeg" "${OUT}/tools/"
cp "${FFMPEG}/COPYING.LGPLv2.1" "${OUT}/licenses/LGPL-2.1.txt"
# Linked into FFmpeg; their licences ask for the notices to travel with it.
for library in libvorbis-dev libogg-dev libspeex-dev; do
    cp "/usr/share/doc/${library}/copyright" "${OUT}/licenses/${library%-dev}.txt"
done
cp /usr/bin/pacat "${OUT}/tools/pacat.bin"
printf '%s\n' '#!/bin/sh' 'here=$(dirname "$(readlink -f "$0")")' \
    'LD_LIBRARY_PATH="$here/../lib:$here/lib" exec "$here/pacat.bin" "$@"' > "${OUT}/tools/pacat"
chmod +x "${OUT}/tools/pacat"

# Left to the host: the C library, what graphics drivers must agree with, and PipeWire.
host='^(ld-linux.*|lib(c|m|dl|rt|pthread|resolv|util|anl)\.so.*|lib(gcc_s|stdc\+\+)\.so.*|lib(GL|GLX|GLdispatch|EGL|OpenGL|drm|gbm|vulkan)\.so.*|lib(X11|X11-xcb|xcb|xcb-dri[23]|xcb-glx|Xext|Xau|Xdmcp)\.so.*|libwayland-(client|egl|server)\.so.*|lib(fontconfig|freetype|expat|asound)\.so.*|libpipewire-.*|libz\.so.*)$'
export LD_LIBRARY_PATH="${QT}/lib"
missing=""
# Repeated until nothing new appears, since plugins bring their own dependencies.
while :; do
    added=0
    while read -r name _ path _; do
        [[ "${name}" =~ ${host} ]] && continue
        if [[ "${path}" != /* ]]; then
            missing+="${name} "
        elif [[ ! -e "${OUT}/lib/${name}" ]]; then
            cp -L "${path}" "${OUT}/lib/${name}"
            added=1
        fi
    done < <(find "${OUT}" -type f \( -name '*.so*' -o -name gasp -o -name gaspd -o -name pacat.bin \) -print0 \
             | xargs -0 ldd 2>/dev/null | awk '$2 == "=>"')
    (( added )) || break
done
[[ -z "${missing}" ]] || { echo "Libraries not found: ${missing}" >&2; exit 1; }

# libpulse uses X11, which a headless server may lack. Kept apart, so that only pacat sees these copies
# and the console uses the system's, which match its graphics drivers.
mkdir -p "${OUT}/tools/lib"
ldd "${OUT}/tools/pacat.bin" | awk '$1 ~ /^lib(X|xcb)/ && $3 ~ /^\// {print $3}' | while read -r path; do
    cp -L "${path}" "${OUT}/tools/lib/"
done

find "${OUT}" -type f \( -name '*.so*' -o -name gasp -o -name gaspd -o -name pacat.bin \) -exec strip --strip-unneeded {} +
cat > "${OUT}/licenses/README.txt" <<NOTICE
This archive includes other projects' software, each under its own licence:
Qt ${QT_VERSION} (LGPL-3.0, https://www.qt.io, sources at https://download.qt.io), FFmpeg, LAME and Opus
(LGPL-2.1, built from Ubuntu 22.04's source packages), libvorbis, libogg and Speex (BSD), PulseAudio's pacat and libpulse (LGPL-2.1),
and libraries from Ubuntu 22.04. They are linked dynamically, or are separate programs, and can be replaced.
NOTICE
echo "==> Done: ${OUT}"
