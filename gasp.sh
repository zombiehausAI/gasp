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
    local out_dir="${ROOT_DIR}/dist/linux-x64"
    rm -rf "${out_dir}"
    mkdir -p "${out_dir}"

    echo "Publishing gasp (desktop UI)..."
    dotnet publish "${ROOT_DIR}/src/Gasp.App/Gasp.App.csproj" \
        -c Release -r linux-x64 --self-contained true \
        -p:PublishSingleFile=false -o "${out_dir}/gasp"

    echo "Publishing gaspd (daemon)..."
    dotnet publish "${ROOT_DIR}/src/Gasp.Daemon/Gasp.Daemon.csproj" \
        -c Release -r linux-x64 --self-contained true \
        -p:PublishSingleFile=true -o "${out_dir}/gaspd"

    echo "Published to ${out_dir}"
}

cmd_install() {
    local prefix="${HOME}/.local"
    local opt_dir="${prefix}/share/gasp"
    local bin_dir="${prefix}/bin"
    local app_dir="${prefix}/share/applications"
    local systemd_dir="${HOME}/.config/systemd/user"

    cmd_publish

    rm -rf "${opt_dir}"
    mkdir -p "${opt_dir}" "${bin_dir}" "${app_dir}" "${systemd_dir}"

    cp -r "${ROOT_DIR}/dist/linux-x64/gasp/"* "${opt_dir}/"
    cp "${ROOT_DIR}/dist/linux-x64/gaspd/gaspd" "${opt_dir}/gaspd"
    cp "${ROOT_DIR}/packaging/uninstall.sh" "${opt_dir}/uninstall.sh"
    chmod +x "${opt_dir}/gasp" "${opt_dir}/gaspd" "${opt_dir}/uninstall.sh"

    ln -sf "${opt_dir}/gasp" "${bin_dir}/gasp"
    ln -sf "${opt_dir}/gaspd" "${bin_dir}/gaspd"

    local icon_svg="${prefix}/share/icons/hicolor/scalable/apps" icon_png="${prefix}/share/icons/hicolor/512x512/apps"
    mkdir -p "${icon_svg}" "${icon_png}"
    cp "${ROOT_DIR}/packaging/gasp.svg" "${icon_svg}/gasp.svg"
    cp "${ROOT_DIR}/packaging/gasp.png" "${icon_png}/gasp.png"
    sed "s|__EXEC_PATH__|${bin_dir}/gasp|g" "${ROOT_DIR}/packaging/gasp.desktop" > "${app_dir}/gasp.desktop"
    sed "s|__EXEC_PATH__|${bin_dir}/gaspd|g" "${ROOT_DIR}/packaging/gaspd.service" > "${systemd_dir}/gaspd.service"

    command -v kbuildsycoca6 >/dev/null && kbuildsycoca6 >/dev/null 2>&1 || true
    echo "Installed gasp and gaspd to ${bin_dir}"
    echo "Run 'gasp' to launch the studio console, or 'systemctl --user enable --now gaspd' for the background daemon."
}

cmd_uninstall() {
    bash "${ROOT_DIR}/packaging/uninstall.sh" "${1:-}"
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
