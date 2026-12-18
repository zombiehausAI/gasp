#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VERSION="$(cat "${ROOT_DIR}/VERSION" 2>/dev/null || echo "1.0.0")"

usage() {
    cat <<EOF
gasp v${VERSION} — Linux Broadcast Console & Daemon Manager

Usage: ./gasp.sh <command>

Commands:
  build       Build the entire solution (Gasp.Core, gaspd, gasp, tests)
  test        Run all unit tests (Gasp.Tests)
  run         Launch the gasp desktop console (Photino + MudBlazor)
  daemon      Launch gaspd (headless background broadcast daemon)
  publish     Publish self-contained Linux x64 release binaries to dist/
  install     Install gasp & gaspd locally (~/.local/bin, .desktop, systemd)
  uninstall   Remove local installation
  doctor      Check Linux audio (PipeWire/PulseAudio), FFmpeg, and runtime deps
  help        Show this help message
EOF
}

detect_pkg_hint() {
    if command -v zypper >/dev/null 2>&1; then
        echo "sudo zypper install -y ffmpeg pulseaudio-utils playerctl"
    elif command -v apt-get >/dev/null 2>&1; then
        echo "sudo apt-get update && sudo apt-get install -y ffmpeg pulseaudio-utils playerctl libwebkit2gtk-4.1-0"
    elif command -v dnf >/dev/null 2>&1; then
        echo "sudo dnf install -y ffmpeg pulseaudio-utils playerctl webkit2gtk4.1"
    elif command -v pacman >/dev/null 2>&1; then
        echo "sudo pacman -S --needed ffmpeg libpulse playerctl webkit2gtk-4.1"
    else
        echo "Install ffmpeg, pulseaudio-utils (pactl/parec/pacat), playerctl, and webkit2gtk"
    fi
}

cmd_doctor() {
    echo "=== gasp System Diagnostics ==="
    for tool in dotnet ffmpeg ffprobe pactl parec pacat playerctl python3; do
        if command -v "$tool" >/dev/null 2>&1; then
            echo "  [OK]   $tool -> $(command -v "$tool")"
        else
            echo "  [MISS] $tool"
        fi
    done

    if command -v pactl >/dev/null 2>&1; then
        local srv
        srv="$(pactl info 2>/dev/null | grep -i "Server Name:" | cut -d: -f2- | xargs || true)"
        echo "  [AUDIO] ${srv:-Not running}"
    fi

    echo ""
    echo "Distro install command for missing tools:"
    echo "  $(detect_pkg_hint)"
}

cmd_build() {
    dotnet build "${ROOT_DIR}/Gasp.slnx"
}

cmd_test() {
    dotnet test "${ROOT_DIR}/tests/Gasp.Tests/Gasp.Tests.csproj" --verbosity minimal
}

cmd_run() {
    dotnet run --project "${ROOT_DIR}/src/Gasp.App/Gasp.App.csproj"
}

cmd_daemon() {
    dotnet run --project "${ROOT_DIR}/src/Gasp.Daemon/Gasp.Daemon.csproj"
}

cmd_publish() {
    # VERSION is the single source of truth; stamp it into the assemblies so the in-app updater can compare.
    local ver_args=("-p:Version=${VERSION}" "-p:AssemblyVersion=${VERSION}.0" "-p:FileVersion=${VERSION}.0" "-p:InformationalVersion=${VERSION}")
    local out_dir="${ROOT_DIR}/dist/linux-x64"
    rm -rf "${out_dir}"
    mkdir -p "${out_dir}"

    echo "Publishing gasp (desktop UI)..."
    dotnet publish "${ROOT_DIR}/src/Gasp.App/Gasp.App.csproj" \
        -c Release -r linux-x64 --self-contained true "${ver_args[@]}" \
        -p:PublishSingleFile=false -o "${out_dir}/gasp"

    echo "Publishing gaspd (daemon)..."
    dotnet publish "${ROOT_DIR}/src/Gasp.Daemon/Gasp.Daemon.csproj" \
        -c Release -r linux-x64 --self-contained true "${ver_args[@]}" \
        -p:PublishSingleFile=false -o "${out_dir}/gaspd"

    echo "Published to ${out_dir}"
}

cmd_install() {
    cmd_publish
    local stage="${ROOT_DIR}/dist/gasp-local-stage"
    rm -rf "${stage}"
    mkdir -p "${stage}"
    cp -r "${ROOT_DIR}/dist/linux-x64/gasp/"* "${stage}/"
    # gaspd is not a single file any more: it serves the remote console's web assets from wwwroot/.
    # It shares the self-contained runtime with gasp, so the two publishes merge into one folder.
    cp -r "${ROOT_DIR}/dist/linux-x64/gaspd/"* "${stage}/"
    cp "${ROOT_DIR}/packaging/"{gasp.desktop,gaspd.service,gasp.svg,gasp.png,install.sh} "${stage}/"
    echo "${VERSION}" > "${stage}/VERSION"
    chmod +x "${stage}/gasp" "${stage}/gaspd" "${stage}/install.sh"
    "${stage}/install.sh" install
    rm -rf "${stage}"
}

cmd_uninstall() {
    bash "${ROOT_DIR}/packaging/install.sh" uninstall "${1:-}"
}

case "${1:-help}" in
    build)     cmd_build ;;
    test)      cmd_test ;;
    run)       cmd_run ;;
    daemon)    cmd_daemon ;;
    publish)   cmd_publish ;;
    install)   cmd_install ;;
    uninstall) cmd_uninstall "${2:-}" ;;
    doctor)    cmd_doctor ;;
    help|-h|--help) usage ;;
    *)
        echo "Unknown command: $1"
        usage
        exit 1
        ;;
esac
