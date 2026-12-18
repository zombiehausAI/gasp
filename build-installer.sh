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
    # gaspd is a normal self-contained publish (not a single file): it serves the remote console's web
    # assets from wwwroot/. It shares the runtime with gasp, so merge it into the same folder.
    cp -r "${OUT_DIR}/${ARCH}/gaspd/"* "${STAGE_DIR}/"
    cp "${ROOT_DIR}/packaging/gasp.desktop" "${STAGE_DIR}/gasp.desktop"
    cp "${ROOT_DIR}/packaging/gaspd.service" "${STAGE_DIR}/gaspd.service"
    cp "${ROOT_DIR}/packaging/gasp.svg" "${STAGE_DIR}/gasp.svg"
    cp "${ROOT_DIR}/packaging/gasp.png" "${STAGE_DIR}/gasp.png"
    cp "${ROOT_DIR}/packaging/install.sh" "${STAGE_DIR}/install.sh"
    echo "${VERSION}" > "${STAGE_DIR}/VERSION"
    cp "${ROOT_DIR}/LICENSE" "${STAGE_DIR}/LICENSE"
    cp "${ROOT_DIR}/README.md" "${STAGE_DIR}/README.md"
    chmod +x "${STAGE_DIR}/gasp" "${STAGE_DIR}/gaspd" "${STAGE_DIR}/install.sh"
}

build_targz() {
    local pkg_dir="${OUT_DIR}/gasp-v${VERSION}-${ARCH}"
    rm -rf "${pkg_dir}"
    cp -r "${STAGE_DIR}" "${pkg_dir}"
    local tarball="${OUT_DIR}/gasp-v${VERSION}-${ARCH}.tar.gz"
    tar -C "${OUT_DIR}" -czf "${tarball}" "gasp-v${VERSION}-${ARCH}"
    rm -rf "${pkg_dir}"
    (cd "${OUT_DIR}" && sha256sum "$(basename "${tarball}")" > "$(basename "${tarball}").sha256")
    cp "${ROOT_DIR}/packaging/install.sh" "${OUT_DIR}/install.sh"
    echo "[OK] tar.gz -> ${tarball} (+ .sha256, standalone install.sh)"
}

prepare_stage

case "${TARGET}" in
    all|targz) build_targz ;;
    *)
        echo "Usage: ./build-installer.sh [targz] [linux-x64|linux-arm64]"
        exit 1
        ;;
esac
