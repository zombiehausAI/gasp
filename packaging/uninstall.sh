#!/usr/bin/env bash
set -euo pipefail

PURGE=false
if [[ "${1:-}" == "--purge" ]]; then
    PURGE=true
fi

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user disable --now gaspd.service 2>/dev/null || true
fi

rm -f "${HOME}/.local/bin/gasp" \
      "${HOME}/.local/bin/gaspd" \
      "${HOME}/.local/share/applications/gasp.desktop" \
      "${HOME}/.local/share/icons/hicolor/scalable/apps/gasp.svg" \
      "${HOME}/.local/share/icons/hicolor/512x512/apps/gasp.png" \
      "${HOME}/.config/systemd/user/gaspd.service"

rm -rf "${HOME}/.local/share/gasp"

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user daemon-reload 2>/dev/null || true
fi

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "${HOME}/.local/share/applications" 2>/dev/null || true
fi

echo "Uninstalled gasp and gaspd from ~/.local."

if [[ "${PURGE}" == "true" ]]; then
    rm -rf "${HOME}/.gasp"
    echo "Purged user data directory ~/.gasp."
else
    echo "User data in ~/.gasp was preserved (run with --purge to remove it too)."
fi
