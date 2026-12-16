#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VERSION="$(cat "${ROOT_DIR}/VERSION" 2>/dev/null || echo "1.0.0")"
TARGET="${1:-all}"
ARCH="${2:-linux-x64}"
OUT_DIR="${ROOT_DIR}/dist"
STAGE_DIR="${OUT_DIR}/gasp-stage"

prepare_stage() {
    "${ROOT_DIR}/gasp.sh" test
    "${ROOT_DIR}/gasp.sh" publish

    rm -rf "${STAGE_DIR}"
    mkdir -p "${STAGE_DIR}"
    cp -r "${OUT_DIR}/${ARCH}/gasp/"* "${STAGE_DIR}/"
    cp "${OUT_DIR}/${ARCH}/gaspd/gaspd" "${STAGE_DIR}/gaspd"
    cp "${ROOT_DIR}/packaging/gasp.desktop" "${STAGE_DIR}/gasp.desktop"
    cp "${ROOT_DIR}/packaging/gaspd.service" "${STAGE_DIR}/gaspd.service"
    cp "${ROOT_DIR}/packaging/gasp.svg" "${STAGE_DIR}/gasp.svg"
    cp "${ROOT_DIR}/packaging/gasp.png" "${STAGE_DIR}/gasp.png"
    cp "${ROOT_DIR}/packaging/install.sh" "${STAGE_DIR}/install.sh"
    cp "${ROOT_DIR}/packaging/uninstall.sh" "${STAGE_DIR}/uninstall.sh"
    cp "${ROOT_DIR}/LICENSE" "${STAGE_DIR}/LICENSE"
    cp "${ROOT_DIR}/README.md" "${STAGE_DIR}/README.md"
    chmod +x "${STAGE_DIR}/gasp" "${STAGE_DIR}/gaspd" "${STAGE_DIR}/install.sh" "${STAGE_DIR}/uninstall.sh"
}

build_targz() {
    local pkg_dir="${OUT_DIR}/gasp-v${VERSION}-${ARCH}"
    rm -rf "${pkg_dir}"
    cp -r "${STAGE_DIR}" "${pkg_dir}"
    local tarball="${OUT_DIR}/gasp-v${VERSION}-${ARCH}.tar.gz"
    tar -C "${OUT_DIR}" -czf "${tarball}" "gasp-v${VERSION}-${ARCH}"
    rm -rf "${pkg_dir}"
    echo "[OK] tar.gz -> ${tarball}"
}

build_appimage() {
    if ! command -v appimagetool >/dev/null 2>&1; then
        echo "[SKIP] appimage: appimagetool not installed."
        return 0
    fi

    local appdir="${OUT_DIR}/Gasp.AppDir"
    rm -rf "${appdir}"
    mkdir -p "${appdir}/usr/bin" "${appdir}/usr/share/icons/hicolor/scalable/apps"
    cp -r "${STAGE_DIR}/"* "${appdir}/usr/bin/"
    cp "${STAGE_DIR}/gasp.svg" "${appdir}/gasp.svg"
    cp "${STAGE_DIR}/gasp.svg" "${appdir}/usr/share/icons/hicolor/scalable/apps/gasp.svg"
    sed 's|__EXEC_PATH__|gasp|g' "${STAGE_DIR}/gasp.desktop" > "${appdir}/gasp.desktop"

    cat > "${appdir}/AppRun" <<'EOF'
#!/usr/bin/env bash
HERE="$(dirname "$(readlink -f "${0}")")"
exec "${HERE}/usr/bin/gasp" "$@"
EOF
    chmod +x "${appdir}/AppRun"

    local appimage="${OUT_DIR}/gasp-v${VERSION}-x86_64.AppImage"
    ARCH=x86_64 appimagetool "${appdir}" "${appimage}"
    rm -rf "${appdir}"
    echo "[OK] appimage -> ${appimage}"
}

build_flatpak() {
    if ! command -v flatpak-builder >/dev/null 2>&1; then
        echo "[SKIP] flatpak: flatpak-builder not installed (openSUSE: sudo zypper install flatpak-builder)."
        return 0
    fi

    local fp_build="${OUT_DIR}/flatpak_build"
    local fp_repo="${OUT_DIR}/flatpak_repo"
    rm -rf "${fp_build}" "${fp_repo}"
    flatpak-builder --force-clean --repo="${fp_repo}" "${fp_build}" "${ROOT_DIR}/packaging/org.zombiehaus.gasp.yml"
    local bundle="${OUT_DIR}/gasp-v${VERSION}.flatpak"
    flatpak build-bundle "${fp_repo}" "${bundle}" org.zombiehaus.gasp
    rm -rf "${fp_build}" "${fp_repo}"
    echo "[OK] flatpak -> ${bundle}"
}

prepare_stage

case "${TARGET}" in
    all)
        build_targz
        build_appimage
        build_flatpak
        ;;
    targz)    build_targz ;;
    appimage) build_appimage ;;
    flatpak)  build_flatpak ;;
    *)
        echo "Usage: ./build-installer.sh [all|targz|appimage|flatpak] [linux-x64|linux-arm64]"
        exit 1
        ;;
esac
