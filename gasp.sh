#!/usr/bin/env bash
# gasp: one script for developing, installing and running.
#   In the source tree it builds and runs from qt/build, with data kept apart from your installed gasp.
#   In a release archive, or installed as 'gaspctl', it installs, updates and controls the service.
# Everything is per user; root is never needed.
set -euo pipefail

REPO="${GASP_REPO:-zombiehausAI/gasp}"
PLATFORM="linux-x64"

: "${HOME:?HOME is not set}"
PREFIX="${HOME}/.local"
OPT_DIR="${PREFIX}/share/gasp"
BIN_DIR="${PREFIX}/bin"
APP_DIR="${PREFIX}/share/applications"
ICON_SVG_DIR="${PREFIX}/share/icons/hicolor/scalable/apps"
ICON_PNG_DIR="${PREFIX}/share/icons/hicolor/512x512/apps"
SYSTEMD_DIR="${XDG_CONFIG_HOME:-${HOME}/.config}/systemd/user"
DATA_DIR="${HOME}/.gasp"
RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
SERVICE="gaspd.service"

SCRIPT_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
SOURCE=0
[[ -f "${SCRIPT_DIR}/qt/CMakeLists.txt" ]] && SOURCE=1
BUILD_DIR="${GASP_BUILD_DIR:-${SCRIPT_DIR}/qt/build}"

# The development daemon.
DEV_DATA="${GASP_DEV_DATA:-${HOME}/.gasp-dev}"
DEV_PORT="${GASP_DEV_PORT:-19696}"
DEV_SOCKET="${RUNTIME_DIR}/gasp-dev/control.sock"

WORK_DIR=""
DEV_PID=""

if [[ -t 1 && -z "${NO_COLOR:-}" ]]; then
    RED=$'\e[31m'; GREEN=$'\e[32m'; YELLOW=$'\e[33m'; BOLD=$'\e[1m'; RESET=$'\e[0m'
else
    RED=""; GREEN=""; YELLOW=""; BOLD=""; RESET=""
fi
info() { echo "${BOLD}==>${RESET} $*"; }
ok()   { echo "${GREEN}[ok]${RESET} $*"; }
warn() { echo "${YELLOW}[warn]${RESET} $*" >&2; }
die()  { echo "${RED}[error]${RESET} $*" >&2; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }

# Must not end in a failing test: under set -e that would turn a successful run into exit status 1.
cleanup() {
    if [[ -n "${DEV_PID}" ]]; then
        kill "${DEV_PID}" 2>/dev/null || true
        wait "${DEV_PID}" 2>/dev/null || true
    fi
    if [[ -n "${WORK_DIR}" ]]; then
        rm -rf "${WORK_DIR:?}"
    fi
    return 0
}
trap cleanup EXIT

usage() {
    local self="gaspctl"
    (( SOURCE )) && self="./gasp.sh"
    [[ -x "${SCRIPT_DIR}/gaspd" ]] && self="./gasp.sh"
    [[ "${SCRIPT_DIR}" == "$(readlink -f "${OPT_DIR}")" ]] && self="gaspctl"
    echo "Usage: ${self} <command>"
    if (( SOURCE )); then
        cat <<USAGE

Development (data in ${DEV_DATA}, port ${DEV_PORT}):
  build                 configure and build into qt/build
  test                  build, then run the tests (no audio server needed)
  dev [--tone]          build, start a daemon and open the console; the daemon stops with it
  daemon [options]      build and run the daemon in the foreground
  run [options]         build and open the console for the development daemon
  key|admin ...         manage remote access of the development daemon
  package               make the self-contained release archive in dist/, testing it on the way
  clean                 delete qt/build

Installed gasp:
  install               build and install into ~/.local
USAGE
    else
        cat <<USAGE

  install [--version X.Y.Z]   install from this archive, or download a release
  run                         open the console, starting the daemon off air if needed
  daemon [options]            run the daemon in the foreground
USAGE
    fi
    cat <<USAGE
  update [--check]      install the newest release (--check only reports; exit 10 if there is one)
  update --pre          include pre-releases (the default when one is installed)
  status                what is installed and running
  start|stop|restart    the background daemon; 'start' and 'restart' put your stations on air
  enable|disable        start the daemon at login (it goes on air then), or not
  logs                  follow the daemon's log
  uninstall [--purge]   remove gasp (--purge also deletes ${DATA_DIR})
  doctor                check for required programs and libraries
USAGE
}

# ---------------------------------------------------------------- checks

distro() {
    [[ -r /etc/os-release ]] || return 0
    # shellcheck disable=SC1091
    (. /etc/os-release; echo " ${ID:-} ${ID_LIKE:-} ")
}

pkg_hint() {
    case "$(distro)" in
        *" arch"*) echo "sudo pacman -S --needed qt6-base qt6-declarative pipewire libpulse sqlite taglib ffmpeg" ;;
        *) echo "install Qt 6.8+ (base and declarative), PipeWire, pacat (libpulse), SQLite, TagLib 2 and ffmpeg" ;;
    esac
}

# $1 is a directory holding gasp and gaspd. Returns 1 if something required is missing.
check_deps() {
    local dir="${1:-}" missing=() tool binary lib
    for tool in ffmpeg pw-dump pacat; do
        [[ -n "${dir}" && -x "${dir}/tools/${tool}" ]] || have "${tool}" || missing+=("${tool}")
    done
    for binary in gasp gaspd; do
        [[ -n "${dir}" && -x "${dir}/${binary}" ]] || continue
        while read -r lib; do
            missing+=("${lib} (needed by ${binary})")
        done < <(ldd "${dir}/${binary}" 2>&1 | awk '/not found/ {print ($2 == "=>") ? $1 : $0}')
    done
    if (( ${#missing[@]} == 0 )); then
        ok "Required programs and libraries found."
        return 0
    fi
    warn "Missing:"
    printf '         - %s\n' "${missing[@]}" >&2
    warn "Install with:  $(pkg_hint)"
    return 1
}

check_build_deps() {
    local missing=() tool module
    for tool in cmake c++ pkg-config; do
        have "${tool}" || missing+=("${tool}")
    done
    if have pkg-config; then
        for module in libpipewire-0.3 sqlite3 taglib Qt6Core; do
            pkg-config --exists "${module}" || missing+=("${module} (development files)")
        done
    fi
    if (( ${#missing[@]} == 0 )); then
        ok "Build tools found."
        return 0
    fi
    warn "Missing for building:"
    printf '         - %s\n' "${missing[@]}" >&2
    warn "Install with:  $(pkg_hint) base-devel cmake"
    return 1
}

check_arch() {
    case "$(uname -m)" in
        x86_64|amd64) ;;
        *) die "Unsupported architecture $(uname -m); releases are built for ${PLATFORM} only." ;;
    esac
}

# ---------------------------------------------------------------- development

need_source() { (( SOURCE )) || die "'$1' only works in the source tree."; }

cmd_build() {
    need_source build
    have cmake || die "cmake is not installed; see 'doctor'."
    [[ -f "${BUILD_DIR}/CMakeCache.txt" ]] || cmake -S "${SCRIPT_DIR}/qt" -B "${BUILD_DIR}"
    cmake --build "${BUILD_DIR}" -j "$(nproc)"
}

cmd_test() {
    cmd_build
    ctest --test-dir "${BUILD_DIR}" --output-on-failure
}

# Answers if a gasp daemon is listening on the socket $1.
daemon_answers() {
    have curl && curl -fsS --max-time 2 --unix-socket "$1" http://localhost/_gasp/health >/dev/null 2>&1
}

dev_daemon() {
    exec "${BUILD_DIR}/gaspd" --data-dir "${DEV_DATA}" --port "${DEV_PORT}" --control-socket "${DEV_SOCKET}" "$@"
}

cmd_dev() {
    need_source dev
    have curl || die "curl is needed."
    cmd_build
    [[ -x "${BUILD_DIR}/gasp" ]] || die "The console was not built; Qt Quick 6.8+ is needed."
    if daemon_answers "${DEV_SOCKET}"; then
        info "Using the development daemon that is already running."
    else
        dev_daemon "$@" &
        DEV_PID=$!
        local _
        for _ in {1..50}; do
            daemon_answers "${DEV_SOCKET}" && break
            kill -0 "${DEV_PID}" 2>/dev/null || die "The daemon did not start."
            sleep 0.1
        done
    fi
    "${BUILD_DIR}/gasp" --socket "${DEV_SOCKET}"
}

cmd_package() {
    need_source package
    local version name
    version="$(tr -d '[:space:]' < "${SCRIPT_DIR}/VERSION")"
    # CI numbers its test builds: 2.0.0-pre.7 comes before 2.0.0.
    version+="${GASP_BUILD:+-pre.${GASP_BUILD}}"
    name="gasp-v${version}-${PLATFORM}"
    WORK_DIR="$(mktemp -d)"
    mkdir "${WORK_DIR}/${name}"
    build_portable "${WORK_DIR}/${name}"
    add_files "${WORK_DIR}/${name}"
    echo "${version}" > "${WORK_DIR}/${name}/VERSION"
    mkdir -p "${SCRIPT_DIR}/dist"
    tar -C "${WORK_DIR}" -czf "${SCRIPT_DIR}/dist/${name}.tar.gz" "${name}"
    (cd "${SCRIPT_DIR}/dist" && sha256sum "${name}.tar.gz" > "${name}.tar.gz.sha256")
    cp "${SCRIPT_DIR}/gasp.sh" "${SCRIPT_DIR}/dist/install.sh" # to download on its own
    ok "dist/${name}.tar.gz (+ .sha256) and dist/install.sh"
}

# Where the Ubuntu used for release builds is kept, with its downloads.
PORTABLE_DIR="${GASP_PORTABLE_DIR:-${XDG_CACHE_HOME:-${HOME}/.cache}/gasp-portable}"
UBUNTU_BASE="https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release"

# Builds the self-contained programs and libraries into $1, on Ubuntu 22.04.
build_portable() {
    local out="$1"
    if [[ "$(distro)" == *" ubuntu "* ]] && grep -q 'VERSION_ID="22.04"' /etc/os-release && (( EUID == 0 )); then
        bash "${SCRIPT_DIR}/packaging/portable.sh" "${SCRIPT_DIR}" "${out}" "${PORTABLE_DIR}/cache"
        return
    fi
    # Anywhere else: an Ubuntu of our own, entered without root through a user namespace.
    have unshare || die "unshare is needed."
    local root="${PORTABLE_DIR}/root" file want
    local userns=(unshare --map-auto --map-root-user --mount --pid --fork)
    "${userns[@]}" true 2>/dev/null \
        || die "Unprivileged user namespaces are not available; run this in an Ubuntu 22.04 container instead."
    if [[ ! -e "${root}/.complete" ]]; then
        info "Fetching Ubuntu 22.04 for release builds into ${PORTABLE_DIR}"
        mkdir -p "${PORTABLE_DIR}/root"
        read -r want file < <(fetch_text "${UBUNTU_BASE}/SHA256SUMS" | awk '/base-amd64\.tar\.gz$/ {sub(/^\*/, "", $2); print $1, $2}' | sort -V -k2 | tail -n1)
        [[ -n "${file}" ]] || die "Could not find the Ubuntu base image."
        download "${UBUNTU_BASE}/${file}" "${PORTABLE_DIR}/${file}"
        [[ "$(sha256sum "${PORTABLE_DIR}/${file}" | awk '{print $1}')" == "${want}" ]] || die "Checksum mismatch for ${file}."
        "${userns[@]}" tar -xzf "${PORTABLE_DIR}/${file}" -C "${root}"
        "${userns[@]}" touch "${root}/.complete"
    fi
    mkdir -p "${PORTABLE_DIR}/cache"
    # The mounts exist only inside this namespace and go away with it.
    "${userns[@]}" bash -c '
        set -euo pipefail
        root="$1" src="$2" out="$3" cache="$4"
        mkdir -p "$root/src" "$root/out" "$root/cache"
        mount --rbind /dev "$root/dev"
        mount --rbind /sys "$root/sys"
        mount -t proc proc "$root/proc"
        mount -t tmpfs tmpfs "$root/tmp"
        mount --bind "$src" "$root/src"
        mount -o remount,bind,ro "$root/src"
        mount --bind "$out" "$root/out"
        mount --bind "$cache" "$root/cache"
        cp /etc/resolv.conf "$root/etc/resolv.conf"
        exec chroot "$root" /usr/bin/env -i HOME=/root PATH=/usr/sbin:/usr/bin:/sbin:/bin LANG=C.UTF-8 \
            bash /src/packaging/portable.sh /src /out /cache
    ' portable "${root}" "${SCRIPT_DIR}" "${out}" "${PORTABLE_DIR}/cache"
}

# The scripts, launcher files and documents of an installation.
add_files() {
    local out="$1"
    cp "${SCRIPT_DIR}/gasp.sh" "${SCRIPT_DIR}/VERSION" "${SCRIPT_DIR}/LICENSE" "${SCRIPT_DIR}/README.md" "${out}/"
    cp "${SCRIPT_DIR}/packaging/"{gasp.desktop,gaspd.service,gasp.svg,gasp.png,install.sh} "${out}/"
    chmod +x "${out}/gasp.sh" "${out}/install.sh"
}

# An installation built against this system's own libraries, for installing from source.
make_payload() {
    local out="$1"
    [[ -x "${BUILD_DIR}/gasp" && -x "${BUILD_DIR}/gaspd" ]] || die "Both gasp and gaspd must have been built."
    mkdir -p "${out}"
    cp "${BUILD_DIR}/gasp" "${BUILD_DIR}/gaspd" "${out}/"
    if have strip; then
        strip "${out}/gasp" "${out}/gaspd"
    fi
    add_files "${out}"
}

# ---------------------------------------------------------------- install and update

installed_version() {
    [[ -f "${OPT_DIR}/VERSION" ]] && tr -d '[:space:]' < "${OPT_DIR}/VERSION" || true
}

# Versions on stdin, oldest first. A pre-release (2.0.0-pre.3) comes before its release (2.0.0),
# which sort -V only understands when written with a tilde.
version_sort() { sed 's/-pre\./~pre./' | sort -V | sed 's/~pre\./-pre./'; }

# true when $1 is strictly newer than $2
version_gt() {
    [[ "$1" != "$2" && "$(printf '%s\n%s\n' "$1" "$2" | version_sort | tail -n1)" == "$1" ]]
}

download() { # url dest
    if have curl; then
        curl -fL --retry 5 --retry-delay 2 --retry-connrefused --progress-bar -o "$2" "$1"
    elif have wget; then
        wget --tries=5 --waitretry=2 --progress=bar:force -O "$2" "$1"
    else
        die "Need curl or wget to download releases."
    fi
}

fetch_text() { # url
    if have curl; then curl -fsSL --retry 3 --retry-delay 2 --retry-connrefused "$1"
    elif have wget; then wget -q --tries=3 -O - "$1"
    else die "Need curl or wget."
    fi
}

latest_tag() {
    fetch_text "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null \
        | sed -nE 's/.*"tag_name"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/p' | sed -n 1p || true
}

# The newest release or pre-release.
newest_tag() {
    fetch_text "https://api.github.com/repos/${REPO}/releases?per_page=30" 2>/dev/null \
        | grep -oE '"tag_name"[[:space:]]*:[[:space:]]*"v[0-9]+\.[0-9]+\.[0-9]+(-pre\.[0-9]+)?"' \
        | sed -E 's/.*"(v[^"]+)"$/\1/' | version_sort | tail -n1 || true
}

# Downloads, verifies and extracts release $1 (a tag like v2.0.0) into WORK_DIR/payload.
fetch_release() {
    local tag="$1"
    [[ "${tag}" =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-pre\.[0-9]+)?$ ]] || die "Not a release version: ${tag}"
    have tar || die "tar is required."
    have sha256sum || die "sha256sum is required."
    WORK_DIR="$(mktemp -d)"
    local name="gasp-${tag}-${PLATFORM}.tar.gz"
    local base="https://github.com/${REPO}/releases/download/${tag}"
    info "Downloading ${name}"
    download "${base}/${name}" "${WORK_DIR}/${name}"

    local want got
    want="$(fetch_text "${base}/${name}.sha256" | awk '{print $1}')" || die "The release has no checksum; not installing."
    got="$(sha256sum "${WORK_DIR}/${name}" | awk '{print $1}')"
    [[ -n "${want}" && "${want}" == "${got}" ]] || die "Checksum mismatch for ${name}; not installing."
    ok "Checksum verified."

    mkdir -p "${WORK_DIR}/payload"
    tar -xzf "${WORK_DIR}/${name}" -C "${WORK_DIR}/payload" --strip-components=1
    [[ -x "${WORK_DIR}/payload/gasp" && -f "${WORK_DIR}/payload/install.sh" ]] \
        || die "The download does not look like a gasp release."
}

has_systemd() { have systemctl && systemctl --user show-environment >/dev/null 2>&1; }
daemon_active() { has_systemd && systemctl --user is-active --quiet "${SERVICE}" 2>/dev/null; }

# 2.0 is not yet a full replacement for 1.x, so replacing 1.x has to be asked for.
confirm_replacing_1x() {
    local previous="$1" next="$2" reply=""
    [[ "${previous}" == 1.* && "${next}" != 1.* ]] || return 0
    [[ "${GASP_UPDATE:-}" == "1" || "${GASP_REPLACE_1X:-}" == "1" ]] && return 0
    warn "This replaces your installed gasp v${previous} with v${next}, which does not yet have all of 1.x's features."
    warn "Your data in ${DATA_DIR} is kept."
    [[ -t 0 ]] || die "Set GASP_REPLACE_1X=1 to go ahead."
    read -r -p "Replace it? [y/N] " reply
    [[ "${reply}" == [yY]* ]] || die "Nothing was changed."
}

install_payload() { # payload directory
    local src="$1" previous next was_active=0
    [[ "$(readlink -f "${src}")" != "$(readlink -f "${OPT_DIR}")" ]] \
        || die "That is the installed copy; use 'update' instead."
    previous="$(installed_version)"
    next="$(tr -d '[:space:]' < "${src}/VERSION")"
    confirm_replacing_1x "${previous}" "${next}"
    daemon_active && was_active=1

    info "Installing gasp v${next} ${previous:+(replacing v${previous}) }into ${OPT_DIR}"
    mkdir -p "${PREFIX}/share" "${BIN_DIR}" "${APP_DIR}" "${ICON_SVG_DIR}" "${ICON_PNG_DIR}" "${SYSTEMD_DIR}"

    # Stage next to the target, then swap, so a failed copy never leaves half an installation.
    rm -rf "${OPT_DIR:?}.new" "${OPT_DIR:?}.old"
    mkdir -p "${OPT_DIR}.new"
    cp -a "${src}/." "${OPT_DIR}.new/"
    chmod +x "${OPT_DIR}.new/gasp" "${OPT_DIR}.new/gaspd" "${OPT_DIR}.new/gasp.sh" "${OPT_DIR}.new/install.sh"
    [[ -d "${OPT_DIR}" ]] && mv "${OPT_DIR}" "${OPT_DIR}.old"
    if ! mv "${OPT_DIR}.new" "${OPT_DIR}"; then
        [[ -d "${OPT_DIR}.old" ]] && mv "${OPT_DIR}.old" "${OPT_DIR}"
        die "Could not move the new version into place; the previous one was restored."
    fi
    rm -rf "${OPT_DIR:?}.old"

    ln -sf "${OPT_DIR}/gasp" "${BIN_DIR}/gasp"
    ln -sf "${OPT_DIR}/gaspd" "${BIN_DIR}/gaspd"
    ln -sf "${OPT_DIR}/gasp.sh" "${BIN_DIR}/gaspctl"
    ln -sf "${OPT_DIR}/gasp.sh" "${BIN_DIR}/gasp-install" # the 1.x name

    cp "${OPT_DIR}/gasp.svg" "${ICON_SVG_DIR}/gasp.svg"
    cp "${OPT_DIR}/gasp.png" "${ICON_PNG_DIR}/gasp.png"
    sed "s|__EXEC_PATH__|${BIN_DIR}/gaspctl|g" "${OPT_DIR}/gasp.desktop" > "${APP_DIR}/gasp.desktop"
    sed "s|__EXEC_PATH__|${BIN_DIR}/gaspd|g" "${OPT_DIR}/gaspd.service" > "${SYSTEMD_DIR}/${SERVICE}"

    if has_systemd; then
        systemctl --user daemon-reload 2>/dev/null || true
        if (( was_active )); then
            if [[ "${GASP_NO_DAEMON_RESTART:-}" == "1" ]]; then
                # The caller is the running daemon: restarting it here would kill this script too.
                ok "gaspd was updated; restart it to use the new version."
            else
                systemctl --user restart "${SERVICE}" && ok "Restarted gaspd with the new version."
            fi
        fi
    fi
    have update-desktop-database && update-desktop-database "${APP_DIR}" 2>/dev/null || true
    have gtk-update-icon-cache && gtk-update-icon-cache -q -t "${PREFIX}/share/icons/hicolor" 2>/dev/null || true

    ok "Installed gasp v$(installed_version)."
    case ":${PATH}:" in
        *":${BIN_DIR}:"*) ;;
        *) warn "${BIN_DIR} is not on your PATH." ;;
    esac
    [[ "${GASP_UPDATE:-}" == "1" ]] || echo "Open gasp from your application menu, or run 'gaspctl run'."
}

cmd_install() {
    local want=""
    while (( $# )); do
        case "$1" in
            --version) [[ $# -ge 2 ]] || die "--version needs a number."; want="v${2#v}"; shift 2 ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    check_arch
    if [[ -n "${want}" ]] || { (( ! SOURCE )) && [[ ! -x "${SCRIPT_DIR}/gaspd" \
            || "${SCRIPT_DIR}" == "$(readlink -f "${OPT_DIR}")" ]]; }; then
        want="${want:-$(latest_tag)}"
        [[ -n "${want}" ]] || die "Could not find a release (no network, or none published)."
        fetch_release "${want}"
        # The release's own installer, so that it installs the way that version expects.
        bash "${WORK_DIR}/payload/install.sh" install
    elif (( SOURCE )); then
        check_build_deps || die "Cannot build."
        cmd_build
        WORK_DIR="$(mktemp -d)"
        make_payload "${WORK_DIR}/payload"
        check_deps "${WORK_DIR}/payload" || true
        install_payload "${WORK_DIR}/payload"
    else
        check_deps "${SCRIPT_DIR}" || true
        install_payload "${SCRIPT_DIR}"
    fi
}

cmd_update() {
    local check_only=0 pre=0
    while (( $# )); do
        case "$1" in
            --check) check_only=1; shift ;;
            --pre) pre=1; shift ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    check_arch
    local current latest
    current="$(installed_version)"
    [[ -n "${current}" ]] || die "gasp is not installed; use 'install' first."
    # Someone running a pre-release follows the pre-releases.
    [[ "${current}" == *-pre.* ]] && pre=1
    if (( pre )); then latest="$(newest_tag)"; else latest="$(latest_tag)"; fi
    [[ -n "${latest}" ]] || die "Could not reach GitHub to check for releases."
    if ! version_gt "${latest#v}" "${current}"; then
        ok "gasp v${current} is up to date."
        return 0
    fi
    info "Update available: v${current} -> ${latest}"
    if (( check_only )); then
        return 10
    fi
    fetch_release "${latest}"
    GASP_UPDATE=1 bash "${WORK_DIR}/payload/install.sh" install
}

cmd_uninstall() {
    local purge=0
    while (( $# )); do
        case "$1" in
            --purge) purge=1; shift ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    if has_systemd; then
        systemctl --user disable --now "${SERVICE}" 2>/dev/null || true
    fi
    rm -f "${BIN_DIR:?}/gasp" "${BIN_DIR:?}/gaspd" "${BIN_DIR:?}/gaspctl" "${BIN_DIR:?}/gasp-install" \
          "${APP_DIR:?}/gasp.desktop" "${ICON_SVG_DIR:?}/gasp.svg" "${ICON_PNG_DIR:?}/gasp.png" \
          "${SYSTEMD_DIR:?}/gaspd.service"
    rm -rf "${OPT_DIR:?}" "${OPT_DIR:?}.new" "${OPT_DIR:?}.old"
    if has_systemd; then
        systemctl --user daemon-reload 2>/dev/null || true
    fi
    have update-desktop-database && update-desktop-database "${APP_DIR}" 2>/dev/null || true
    ok "Uninstalled gasp."
    if (( purge )); then
        rm -rf "${DATA_DIR:?}"
        ok "Deleted ${DATA_DIR}."
    else
        echo "Your data in ${DATA_DIR} was kept (--purge deletes it)."
    fi
}

# ---------------------------------------------------------------- the installed daemon

need_service() {
    has_systemd || die "No systemd user session; run 'daemon' instead."
    [[ -f "${SYSTEMD_DIR}/${SERVICE}" ]] || die "gasp is not installed; use 'install' first."
}

# While this file exists the daemon starts with its stations off air.
OFF_AIR="${RUNTIME_DIR}/gasp/off-air"

cmd_service() {
    need_service
    case "$1" in
        start|restart) rm -f "${RUNTIME_DIR:?}/gasp/off-air" ;;
    esac
    systemctl --user "$1" "${SERVICE}"
    ok "$1: done"
}

cmd_logs() {
    have journalctl || die "journalctl is not available."
    exec journalctl --user -u "${SERVICE}" -n 100 -f
}

# Opens the console. A daemon that has to be started for it stays off air until the host says so.
cmd_run_installed() {
    local console="${SCRIPT_DIR}/gasp"
    [[ -x "${console}" ]] || die "gasp is not installed."
    if ! daemon_answers "${RUNTIME_DIR}/gasp/control.sock"; then
        if has_systemd && [[ -f "${SYSTEMD_DIR}/${SERVICE}" ]]; then
            mkdir -p "${RUNTIME_DIR}/gasp"
            chmod 700 "${RUNTIME_DIR}/gasp"
            : > "${OFF_AIR}"
            systemctl --user start "${SERVICE}" || warn "The daemon did not start; see 'gaspctl logs'."
        else
            warn "The daemon is not running; start it with 'daemon' in another terminal."
        fi
    fi
    exec "${console}" "$@"
}

cmd_status() {
    local version latest
    version="$(installed_version)"
    if [[ -z "${version}" ]]; then
        echo "installed:  no"
    else
        echo "installed:  v${version} in ${OPT_DIR}"
        if has_systemd; then
            echo "daemon:     $(systemctl --user is-active "${SERVICE}" 2>/dev/null || true)," \
                 "at login: $(systemctl --user is-enabled "${SERVICE}" 2>/dev/null || true)"
        fi
        if [[ "${version}" == *-pre.* ]]; then latest="$(newest_tag)"; else latest="$(latest_tag)"; fi
        if [[ -z "${latest}" ]]; then
            echo "latest:     unknown (offline or no releases)"
        elif version_gt "${latest#v}" "${version}"; then
            echo "latest:     ${latest}  <- update available"
        else
            echo "latest:     ${latest} (you are up to date)"
        fi
    fi
    if [[ -d "${DATA_DIR}" ]]; then
        echo "user data:  ${DATA_DIR}"
    fi
    if (( SOURCE )); then
        if [[ -x "${BUILD_DIR}/gaspd" ]]; then
            echo "build:      ${BUILD_DIR}"
        else
            echo "build:      none"
        fi
        if daemon_answers "${DEV_SOCKET}"; then
            echo "dev daemon: running (port ${DEV_PORT}, data ${DEV_DATA})"
        else
            echo "dev daemon: not running"
        fi
    fi
}

cmd_doctor() {
    local failed=0 dir="${OPT_DIR}"
    if (( SOURCE )); then
        check_build_deps || failed=1
        dir="${BUILD_DIR}"
    elif [[ -x "${SCRIPT_DIR}/gaspd" ]]; then
        dir="${SCRIPT_DIR}"
    fi
    check_deps "${dir}" || failed=1
    return "${failed}"
}

main() {
    local command="${1:-help}"
    [[ $# -gt 0 ]] && shift
    case "${command}" in
        build)     cmd_build ;;
        test)      cmd_test ;;
        dev)       cmd_dev "$@" ;;
        package)   cmd_package ;;
        clean)     need_source clean; rm -rf "${BUILD_DIR:?}" ;;
        daemon)
            if (( SOURCE )); then cmd_build; dev_daemon "$@"; else exec "${SCRIPT_DIR}/gaspd" "$@"; fi ;;
        run)
            if (( SOURCE )); then cmd_build; exec "${BUILD_DIR}/gasp" --socket "${DEV_SOCKET}" "$@"
            else cmd_run_installed "$@"; fi ;;
        key|admin)
            if (( SOURCE )); then cmd_build; GASP_DATA_DIR="${DEV_DATA}" exec "${BUILD_DIR}/gaspd" "${command}" "$@"
            else exec "${SCRIPT_DIR}/gaspd" "${command}" "$@"; fi ;;
        install)   cmd_install "$@" ;;
        update)    cmd_update "$@" ;;
        uninstall) cmd_uninstall "$@" ;;
        start|stop|restart|enable|disable) cmd_service "${command}" ;;
        logs)      cmd_logs ;;
        status)    cmd_status ;;
        doctor|deps) cmd_doctor ;;
        help|-h|--help) usage ;;
        *) usage; die "Unknown command: ${command}" ;;
    esac
}

# Single exit point: bash has parsed the whole script, so 'uninstall' can safely delete this file.
main "$@"
exit $?
