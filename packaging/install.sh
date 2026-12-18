#!/usr/bin/env bash
# gasp installer / updater. Everything lives in your home directory; root is never needed.
#
#   install.sh install [--version X.Y.Z]   install (from this tarball, or download the latest release)
#   install.sh update  [--check]           install the newest GitHub release (--check only reports)
#   install.sh status                      show what is installed, the service state, and dependencies
#   install.sh uninstall [--purge]         remove gasp (--purge also deletes ~/.gasp user data)
#   install.sh deps                        only check system dependencies
set -euo pipefail

REPO="${GASP_REPO:-zombiehausAI/gasp}"
PLATFORM="linux-x64"

PREFIX="${HOME}/.local"
OPT_DIR="${PREFIX}/share/gasp"
BIN_DIR="${PREFIX}/bin"
APP_DIR="${PREFIX}/share/applications"
ICON_SVG_DIR="${PREFIX}/share/icons/hicolor/scalable/apps"
ICON_PNG_DIR="${PREFIX}/share/icons/hicolor/512x512/apps"
SYSTEMD_DIR="${HOME}/.config/systemd/user"
DATA_DIR="${HOME}/.gasp"

SCRIPT_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
WORK_DIR=""

if [[ -t 1 && -z "${NO_COLOR:-}" ]]; then
    RED=$'\e[31m'; GREEN=$'\e[32m'; YELLOW=$'\e[33m'; BOLD=$'\e[1m'; RESET=$'\e[0m'
else
    RED=""; GREEN=""; YELLOW=""; BOLD=""; RESET=""
fi
info() { echo "${BOLD}==>${RESET} $*"; }
ok()   { echo "${GREEN}[ok]${RESET} $*"; }
warn() { echo "${YELLOW}[warn]${RESET} $*" >&2; }
die()  { echo "${RED}[error]${RESET} $*" >&2; exit 1; }

# Must not end in a failing test: under set -e that would turn a successful run into exit status 1.
cleanup() {
    if [[ -n "${WORK_DIR}" ]]; then
        rm -rf "${WORK_DIR}"
    fi
    return 0
}
trap cleanup EXIT

usage() { sed -n '2,9p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

# ---------------------------------------------------------------- helpers

installed_version() {
    [[ -f "${OPT_DIR}/VERSION" ]] && tr -d '[:space:]' < "${OPT_DIR}/VERSION" || true
}

have() { command -v "$1" >/dev/null 2>&1; }

# true when $1 is strictly newer than $2
version_gt() {
    [[ "$1" != "$2" && "$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -n1)" == "$1" ]]
}

check_arch() {
    case "$(uname -m)" in
        x86_64|amd64) ;;
        *) die "Unsupported architecture $(uname -m); releases are built for ${PLATFORM} only." ;;
    esac
}

pkg_hint() {
    local id="" like=""
    if [[ -r /etc/os-release ]]; then
        # shellcheck disable=SC1091
        id="$(. /etc/os-release; echo "${ID:-}")"; like="$(. /etc/os-release; echo "${ID_LIKE:-}")"
    fi
    case " ${id} ${like} " in
        *" opensuse"*|*" suse"*) echo "sudo zypper install -y ffmpeg pulseaudio-utils playerctl zenity libwebkit2gtk-4_1-0" ;;
        *" debian"*|*" ubuntu"*) echo "sudo apt-get install -y ffmpeg pulseaudio-utils playerctl zenity libwebkit2gtk-4.1-0" ;;
        *" fedora"*|*" rhel"*)   echo "sudo dnf install -y ffmpeg pulseaudio-utils playerctl zenity webkit2gtk4.1" ;;
        *" arch"*)               echo "sudo pacman -S --needed ffmpeg libpulse playerctl zenity webkit2gtk-4.1" ;;
        *)                       echo "install ffmpeg, pulseaudio-utils (pactl/parec/pacat), playerctl, zenity and WebKitGTK 4.1 with your package manager" ;;
    esac
}

# Reports missing system dependencies. Never blocks the install; returns 1 if a required one is missing.
check_deps() {
    local missing_req=() missing_opt=()
    have ffmpeg || missing_req+=("ffmpeg")
    for t in pactl parec pacat; do
        have "$t" || missing_req+=("$t (pulseaudio-utils / libpulse)")
    done
    if have ldconfig && ! ldconfig -p 2>/dev/null | grep -q 'libwebkit2gtk-4\.1'; then
        missing_opt+=("WebKitGTK 4.1 (needed by the desktop console 'gasp'; not by 'gaspd')")
    fi
    have playerctl || missing_opt+=("playerctl (now-playing metadata)")
    have zenity || have kdialog || missing_opt+=("zenity or kdialog (file dialogs)")
    have python3   || missing_opt+=("python3 (Python plugins)")

    if (( ${#missing_req[@]} == 0 && ${#missing_opt[@]} == 0 )); then
        ok "All system dependencies found."
        return 0
    fi
    if (( ${#missing_req[@]} )); then
        warn "Missing REQUIRED dependencies (gasp will not work fully without them):"
        printf '         - %s\n' "${missing_req[@]}" >&2
    fi
    if (( ${#missing_opt[@]} )); then
        warn "Missing optional dependencies:"
        printf '         - %s\n' "${missing_opt[@]}" >&2
    fi
    warn "Install them system-wide with:  $(pkg_hint)"
    (( ${#missing_req[@]} == 0 ))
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
    if have curl; then curl -fsSL --retry 3 --retry-delay 2 --retry-connrefused "$1"; elif have wget; then wget -q --tries=3 -O - "$1"; else die "Need curl or wget."; fi
}

latest_tag() {
    fetch_text "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null \
        | grep -m1 '"tag_name"' | sed -E 's/.*"tag_name"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/' || true
}

# Downloads + verifies + extracts release $1 (tag like v1.2.3) into WORK_DIR/payload.
fetch_release() {
    local tag="$1"
    have tar || die "tar is required."
    WORK_DIR="$(mktemp -d)"
    local name="gasp-${tag}-${PLATFORM}.tar.gz"
    local base="https://github.com/${REPO}/releases/download/${tag}"
    info "Downloading ${name}"
    download "${base}/${name}" "${WORK_DIR}/${name}"

    if have sha256sum && fetch_text "${base}/${name}.sha256" > "${WORK_DIR}/${name}.sha256" 2>/dev/null; then
        local want got
        want="$(awk '{print $1}' "${WORK_DIR}/${name}.sha256")"
        got="$(sha256sum "${WORK_DIR}/${name}" | awk '{print $1}')"
        [[ "${want}" == "${got}" ]] || die "Checksum mismatch for ${name}; refusing to install."
        ok "Checksum verified."
    else
        warn "Could not verify checksum (sha256sum or .sha256 asset unavailable)."
    fi

    mkdir -p "${WORK_DIR}/payload"
    tar -xzf "${WORK_DIR}/${name}" -C "${WORK_DIR}/payload" --strip-components=1
    [[ -x "${WORK_DIR}/payload/gasp" ]] || die "Downloaded archive does not look like a gasp release."
}

# True when this script sits next to a release payload (an extracted tarball), not in the installed copy.
has_payload() {
    [[ -x "${SCRIPT_DIR}/gasp" && -x "${SCRIPT_DIR}/gaspd" && "${SCRIPT_DIR}" != "$(readlink -f "${OPT_DIR}")" ]]
}

daemon_active() { have systemctl && systemctl --user is-active --quiet gaspd.service 2>/dev/null; }

# ---------------------------------------------------------------- commands

do_install_payload() { # payload dir
    local src="$1"
    [[ "$(readlink -f "${src}")" != "$(readlink -f "${OPT_DIR}")" ]] \
        || die "Run install from the extracted release tarball, not from the installed copy (use 'update' instead)."

    local previous was_active=0
    previous="$(installed_version)"
    daemon_active && was_active=1

    info "Installing gasp ${previous:+(replacing v${previous}) }into ${OPT_DIR}"
    mkdir -p "${PREFIX}/share" "${BIN_DIR}" "${APP_DIR}" "${ICON_SVG_DIR}" "${ICON_PNG_DIR}" "${SYSTEMD_DIR}"

    # Stage next to the target, then swap, so a failed copy never leaves a half install.
    rm -rf "${OPT_DIR}.new" "${OPT_DIR}.old"
    mkdir -p "${OPT_DIR}.new"
    cp -a "${src}/." "${OPT_DIR}.new/"
    chmod +x "${OPT_DIR}.new/gasp" "${OPT_DIR}.new/gaspd" "${OPT_DIR}.new/install.sh"
    [[ -d "${OPT_DIR}" ]] && mv "${OPT_DIR}" "${OPT_DIR}.old"
    if ! mv "${OPT_DIR}.new" "${OPT_DIR}"; then
        [[ -d "${OPT_DIR}.old" ]] && mv "${OPT_DIR}.old" "${OPT_DIR}"
        die "Could not move the new version into place; previous version restored."
    fi
    rm -rf "${OPT_DIR}.old"

    ln -sf "${OPT_DIR}/gasp" "${BIN_DIR}/gasp"
    ln -sf "${OPT_DIR}/gaspd" "${BIN_DIR}/gaspd"
    ln -sf "${OPT_DIR}/install.sh" "${BIN_DIR}/gasp-install"

    cp "${OPT_DIR}/gasp.svg" "${ICON_SVG_DIR}/gasp.svg"
    cp "${OPT_DIR}/gasp.png" "${ICON_PNG_DIR}/gasp.png"
    sed "s|__EXEC_PATH__|${BIN_DIR}/gasp|g"  "${OPT_DIR}/gasp.desktop"  > "${APP_DIR}/gasp.desktop"
    sed "s|__EXEC_PATH__|${BIN_DIR}/gaspd|g" "${OPT_DIR}/gaspd.service" > "${SYSTEMD_DIR}/gaspd.service"

    if have systemctl; then
        systemctl --user daemon-reload 2>/dev/null || true
        if (( was_active )); then
            if [[ "${GASP_NO_DAEMON_RESTART:-}" == "1" ]]; then
                # The caller IS the running daemon (in-app update): restarting here would kill this
                # script and the daemon mid-update. It restarts itself when the user asks.
                ok "gaspd was updated; restart it to start using the new version."
            else
                systemctl --user restart gaspd.service 2>/dev/null && ok "Restarted gaspd with the new version."
            fi
        fi
    fi
    have update-desktop-database && update-desktop-database "${APP_DIR}" 2>/dev/null || true
    have gtk-update-icon-cache && gtk-update-icon-cache -q -t "${PREFIX}/share/icons/hicolor" 2>/dev/null || true

    ok "Installed gasp v$(installed_version)."
    case ":${PATH}:" in
        *":${BIN_DIR}:"*) ;;
        *) warn "${BIN_DIR} is not on your PATH; add it to launch 'gasp' from a terminal." ;;
    esac
    if [[ "${GASP_UPDATE:-}" != "1" ]]; then
        echo "Run 'gasp' for the studio console, or 'systemctl --user enable --now gaspd' for the daemon."
    fi
}

cmd_install() {
    local want=""
    while (( $# )); do
        case "$1" in
            --version) want="v${2#v}"; shift 2 ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    check_arch
    check_deps || true   # informational only

    if [[ -z "${want}" ]] && has_payload; then
        do_install_payload "${SCRIPT_DIR}"
    else
        want="${want:-$(latest_tag)}"
        [[ -n "${want}" ]] || die "Could not find the latest release (no network, or no releases published yet)."
        fetch_release "${want}"
        do_install_payload "${WORK_DIR}/payload"
    fi
}

cmd_update() {
    local check_only=0
    while (( $# )); do
        case "$1" in
            --check) check_only=1; shift ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    check_arch
    local current latest
    current="$(installed_version)"
    [[ -n "${current}" ]] || die "gasp is not installed; run '$0 install' first."
    latest="$(latest_tag)"
    [[ -n "${latest}" ]] || die "Could not reach GitHub to check for releases."

    if ! version_gt "${latest#v}" "${current}"; then
        ok "gasp v${current} is up to date."
        return 0
    fi
    info "Update available: v${current} -> ${latest}"
    if (( check_only )); then
        echo "Run '$0 update' to install it."
        return 10   # distinct exit code so scripts can detect "update available"
    fi
    check_deps || true
    fetch_release "${latest}"
    # Hand over to the new release's own installer so install logic stays in step with the version.
    GASP_UPDATE=1 bash "${WORK_DIR}/payload/install.sh" install
}

cmd_status() {
    local ver
    ver="$(installed_version)"
    if [[ -z "${ver}" ]]; then
        echo "gasp: not installed (${OPT_DIR} not found)"
    else
        echo "gasp:        v${ver}"
        echo "location:    ${OPT_DIR}"
        for b in gasp gaspd; do
            if [[ -L "${BIN_DIR}/${b}" && -x "$(readlink -f "${BIN_DIR}/${b}")" ]]; then
                echo "${b}:$(printf '%*s' $((12 - ${#b})) '') ${BIN_DIR}/${b}"
            else
                warn "${BIN_DIR}/${b} is missing or broken (re-run install)."
            fi
        done
        if have systemctl; then
            local en act
            en="$(systemctl --user is-enabled gaspd.service 2>/dev/null || true)"
            act="$(systemctl --user is-active gaspd.service 2>/dev/null || true)"
            echo "daemon:      ${act:-unknown} (${en:-not installed})"
        fi
        pgrep -x gasp >/dev/null 2>&1 && echo "console:     running" || echo "console:     not running"
        [[ -d "${DATA_DIR}" ]] && echo "user data:   ${DATA_DIR}" || echo "user data:   none yet"
        local latest
        latest="$(latest_tag || true)"
        if [[ -z "${latest}" ]]; then
            echo "latest:      unknown (offline or no releases)"
        elif version_gt "${latest#v}" "${ver}"; then
            echo "latest:      ${latest}  <- update available ('gasp-install update')"
        else
            echo "latest:      ${latest} (up to date)"
        fi
    fi
    echo
    check_deps || true
}

cmd_uninstall() {
    local purge=0
    while (( $# )); do
        case "$1" in
            --purge) purge=1; shift ;;
            *) die "Unknown option: $1" ;;
        esac
    done
    if have systemctl; then
        systemctl --user disable --now gaspd.service 2>/dev/null || true
    fi
    rm -f "${BIN_DIR}/gasp" "${BIN_DIR}/gaspd" "${BIN_DIR}/gasp-install" \
          "${APP_DIR}/gasp.desktop" "${ICON_SVG_DIR}/gasp.svg" "${ICON_PNG_DIR}/gasp.png" \
          "${SYSTEMD_DIR}/gaspd.service"
    rm -rf "${OPT_DIR}" "${OPT_DIR}.new" "${OPT_DIR}.old"
    have systemctl && systemctl --user daemon-reload 2>/dev/null || true
    have update-desktop-database && update-desktop-database "${APP_DIR}" 2>/dev/null || true
    ok "Uninstalled gasp and gaspd from ~/.local."
    if (( purge )); then
        rm -rf "${DATA_DIR}"
        ok "Purged user data directory ${DATA_DIR}."
    else
        echo "User data in ${DATA_DIR} was preserved (use --purge to remove it too)."
    fi
}

main() {
    local cmd="${1:-}"
    [[ $# -gt 0 ]] && shift
    case "${cmd}" in
        install)   cmd_install "$@" ;;
        update)    cmd_update "$@" ;;
        status)    cmd_status "$@" ;;
        uninstall) cmd_uninstall "$@" ;;
        deps)      check_deps ;;
        ""|-h|--help|help) usage ;;
        *) usage; die "Unknown command: ${cmd}" ;;
    esac
}

# Single exit point: bash has parsed the whole script, so 'uninstall' can safely delete this file.
main "$@"
exit $?
