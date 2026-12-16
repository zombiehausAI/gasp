#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PREFIX="${HOME}/.local"
OPT_DIR="${PREFIX}/share/gasp"
BIN_DIR="${PREFIX}/bin"
APP_DIR="${PREFIX}/share/applications"
ICON_DIR="${PREFIX}/share/icons/hicolor/scalable/apps"
ICON_PNG_DIR="${PREFIX}/share/icons/hicolor/512x512/apps"
SYSTEMD_DIR="${HOME}/.config/systemd/user"

rm -rf "${OPT_DIR}"
mkdir -p "${OPT_DIR}" "${BIN_DIR}" "${APP_DIR}" "${ICON_DIR}" "${ICON_PNG_DIR}" "${SYSTEMD_DIR}"

cp -r "${SCRIPT_DIR}/"* "${OPT_DIR}/"
chmod +x "${OPT_DIR}/gasp" "${OPT_DIR}/gaspd"

ln -sf "${OPT_DIR}/gasp" "${BIN_DIR}/gasp"
ln -sf "${OPT_DIR}/gaspd" "${BIN_DIR}/gaspd"

cp "${SCRIPT_DIR}/gasp.svg" "${ICON_DIR}/gasp.svg"
cp "${SCRIPT_DIR}/gasp.png" "${ICON_PNG_DIR}/gasp.png"
sed "s|__EXEC_PATH__|${BIN_DIR}/gasp|g" "${SCRIPT_DIR}/gasp.desktop" > "${APP_DIR}/gasp.desktop"
sed "s|__EXEC_PATH__|${BIN_DIR}/gaspd|g" "${SCRIPT_DIR}/gaspd.service" > "${SYSTEMD_DIR}/gaspd.service"

echo "Installed gasp and gaspd to ${BIN_DIR}."
echo "Run 'gasp' to open the studio console, or 'systemctl --user enable --now gaspd' for the daemon."
