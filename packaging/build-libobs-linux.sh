#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

PREFIX="${REPO_ROOT}/third_party/libobs"
OBS_VERSION="33.0.3"
PWAC_VERSION="1.2.2"
UTHASH_VERSION="v2.3.0"
WORK_DIR=""
KEEP_WORK=0
BUILD_PWAC=1
JOBS="$(nproc 2>/dev/null || echo 4)"

usage() {
    cat <<EOF
Usage: $(basename "$0") [options]

Fetches and builds a stripped, headless, UI-free, CEF-free Linux libobs bundle
(OBS Studio + optional obs-pipewire-audio-capture) into third_party/libobs/.

Options:
  --prefix DIR          Install bundle into DIR (default: ${PREFIX})
  --obs-version TAG     OBS Studio git tag (default: ${OBS_VERSION})
  --pwac-version TAG    obs-pipewire-audio-capture git tag (default: ${PWAC_VERSION})
  --uthash-version TAG  uthash git tag if /usr/include/uthash.h absent (default: ${UTHASH_VERSION})
  --work-dir DIR        Scratch directory for fetch/build (default: temporary mktemp dir)
  --jobs N              Parallel build jobs (default: ${JOBS})
  --skip-pwac           Skip building obs-pipewire-audio-capture
  --keep-work           Preserve scratch directory after completion
  -h, --help            Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            PREFIX="$2"
            shift 2
            ;;
        --obs-version)
            OBS_VERSION="$2"
            shift 2
            ;;
        --pwac-version)
            PWAC_VERSION="$2"
            shift 2
            ;;
        --uthash-version)
            UTHASH_VERSION="$2"
            shift 2
            ;;
        --work-dir)
            WORK_DIR="$2"
            shift 2
            ;;
        --jobs)
            JOBS="$2"
            shift 2
            ;;
        --skip-pwac)
            BUILD_PWAC=0
            shift
            ;;
        --keep-work)
            KEEP_WORK=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

for tool in git cmake ninja pkg-config curl; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "Missing required build tool: ${tool}" >&2
        exit 1
    fi
done

REQUIRED_PKGS=(
    simde
    jansson
    x264
    libavcodec
    libavformat
    libavutil
    libswscale
    libswresample
    libpipewire-0.3
    libpulse
    libva
    libva-drm
    libdrm
    wayland-client
    wayland-egl
    egl
    gl
    xcb
    xcb-shm
    xcb-xfixes
    xcb-composite
    xcb-randr
    xcb-xinerama
    x11
    x11-xcb
    libpci
    uuid
    zlib
    gio-2.0
    xkbcommon
)

MISSING_PKGS=()
for pkg in "${REQUIRED_PKGS[@]}"; do
    if ! pkg-config --exists "${pkg}" 2>/dev/null; then
        MISSING_PKGS+=("${pkg}")
    fi
done

if [[ ${#MISSING_PKGS[@]} -gt 0 ]]; then
    echo "Missing required development libraries (pkg-config): ${MISSING_PKGS[*]}" >&2
    exit 1
fi

ENABLE_NVENC_PLUGIN="OFF"
if pkg-config --exists "ffnvcodec >= 12" 2>/dev/null; then
    ENABLE_NVENC_PLUGIN="ON"
    echo "Detected ffnvcodec >= 12; enabling obs-nvenc."
else
    echo "ffnvcodec >= 12 not found; skipping obs-nvenc."
fi

CREATED_WORK_DIR=0
if [[ -z "${WORK_DIR}" ]]; then
    WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/fragman-libobs.XXXXXX")"
    CREATED_WORK_DIR=1
else
    mkdir -p "${WORK_DIR}"
fi

cleanup() {
    if [[ ${KEEP_WORK} -eq 0 && ${CREATED_WORK_DIR} -eq 1 && -d "${WORK_DIR}" ]]; then
        rm -rf "${WORK_DIR}"
    fi
}
trap cleanup EXIT

OBS_SRC="${WORK_DIR}/obs-studio"
PWAC_SRC="${WORK_DIR}/obs-pipewire-audio-capture"
OBS_BUILD="${WORK_DIR}/build-obs"
PWAC_BUILD="${WORK_DIR}/build-pwac"
STAGE_DIR="${WORK_DIR}/stage"
BUNDLE_DIR="${WORK_DIR}/bundle"

if [[ -f /usr/include/uthash.h ]]; then
    UTHASH_INC="/usr/include"
else
    UTHASH_INC="${WORK_DIR}/uthash/include"
    mkdir -p "${UTHASH_INC}"
    if [[ ! -f "${UTHASH_INC}/uthash.h" ]]; then
        echo "Fetching uthash.h (${UTHASH_VERSION})..."
        curl -fsSL "https://raw.githubusercontent.com/troydhanson/uthash/${UTHASH_VERSION}/src/uthash.h" \
            -o "${UTHASH_INC}/uthash.h"
    fi
fi

if [[ ! -d "${OBS_SRC}/.git" ]]; then
    echo "Cloning OBS Studio ${OBS_VERSION} (shallow, no submodules)..."
    git clone --depth 1 --branch "${OBS_VERSION}" https://github.com/obsproject/obs-studio.git "${OBS_SRC}"
fi

cat > "${OBS_SRC}/plugins/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.28...3.30)

if(NOT TARGET libobs)
  message(FATAL_ERROR "OBS Core modules require 'libobs' target.")
endif()

option(ENABLE_NVENC_PLUGIN "Build obs-nvenc when ffnvcodec >= 12 is available" OFF)

set_property(GLOBAL PROPERTY ENABLE_PLUGINS ON)
set_property(GLOBAL APPEND PROPERTY OBS_FEATURES_ENABLED "Core Modules")

if(NOT COMMAND add_core_module)
  macro(add_core_module)
    add_obs_plugin(${ARGN})
  endmacro()
endif()

add_core_module(linux-capture PLATFORMS LINUX FREEBSD OPENBSD)
add_core_module(linux-pipewire PLATFORMS LINUX FREEBSD OPENBSD)
add_core_module(linux-pulseaudio PLATFORMS LINUX FREEBSD OPENBSD)
add_core_module(obs-ffmpeg)
if(ENABLE_NVENC_PLUGIN)
  add_core_module(obs-nvenc PLATFORMS WINDOWS LINUX)
endif()
add_core_module(obs-x264)

if(COMMAND set_obs_core_modules)
  set_obs_core_modules()
endif()
EOF

sed -i '/^add_subdirectory(test\/test-input)$/d; /^add_subdirectory(frontend)$/d' "${OBS_SRC}/CMakeLists.txt"

sed -i \
    -e 's|set(OBS_EXECUTABLE_RPATH ".*")|set(OBS_EXECUTABLE_RPATH "$ORIGIN/;$ORIGIN/lib;$ORIGIN/../lib")|' \
    -e 's|set(OBS_MODULE_RPATH ".*")|set(OBS_MODULE_RPATH "$ORIGIN/;$ORIGIN/lib;$ORIGIN/../lib")|' \
    "${OBS_SRC}/cmake/linux/defaults.cmake"

rm -rf "${OBS_BUILD}" "${STAGE_DIR}" "${BUNDLE_DIR}"

echo "Configuring stripped headless OBS Studio ${OBS_VERSION}..."
cmake -G Ninja \
    -S "${OBS_SRC}" \
    -B "${OBS_BUILD}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="${STAGE_DIR}" \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_COMPILE_WARNING_AS_ERROR=OFF \
    -DOBS_VERSION_OVERRIDE="${OBS_VERSION}" \
    -DUthash_INCLUDE_DIR="${UTHASH_INC}" \
    -DENABLE_FRONTEND=OFF \
    -DENABLE_SCRIPTING=OFF \
    -DENABLE_HEVC=ON \
    -DENABLE_WAYLAND=ON \
    -DENABLE_PULSEAUDIO=ON \
    -DENABLE_PIPEWIRE=ON \
    -DENABLE_NEW_MPEGTS_OUTPUT=OFF \
    -DENABLE_FFMPEG_NVENC=OFF \
    -DENABLE_FFMPEG_LOGGING=OFF \
    -DENABLE_NVENC_PLUGIN="${ENABLE_NVENC_PLUGIN}" \
    -DENABLE_RELOCATABLE=ON \
    -DENABLE_PORTABLE_CONFIG=OFF \
    -DENABLE_TEST_INPUT=OFF \
    -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=OFF

echo "Building OBS Studio (${JOBS} jobs)..."
cmake --build "${OBS_BUILD}" -j"${JOBS}"
cmake --install "${OBS_BUILD}" --strip

if [[ ${BUILD_PWAC} -eq 1 ]]; then
    if [[ ! -d "${PWAC_SRC}/.git" ]]; then
        echo "Cloning obs-pipewire-audio-capture ${PWAC_VERSION}..."
        git clone --depth 1 --branch "${PWAC_VERSION}" \
            https://github.com/dimtpap/obs-pipewire-audio-capture.git "${PWAC_SRC}"
    fi
    rm -rf "${PWAC_BUILD}"
    echo "Configuring obs-pipewire-audio-capture ${PWAC_VERSION}..."
    cmake -G Ninja \
        -S "${PWAC_SRC}" \
        -B "${PWAC_BUILD}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="${STAGE_DIR}" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="${STAGE_DIR}" \
        -DCMAKE_INSTALL_RPATH='$ORIGIN:$ORIGIN/lib:$ORIGIN/../lib' \
        -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=OFF
    echo "Building obs-pipewire-audio-capture (${JOBS} jobs)..."
    cmake --build "${PWAC_BUILD}" -j"${JOBS}"
    cmake --install "${PWAC_BUILD}" --strip
fi

echo "Assembling stripped bundle layout in ${BUNDLE_DIR}..."
mkdir -p \
    "${BUNDLE_DIR}/include" \
    "${BUNDLE_DIR}/lib" \
    "${BUNDLE_DIR}/obs-plugins" \
    "${BUNDLE_DIR}/bin" \
    "${BUNDLE_DIR}/data/libobs" \
    "${BUNDLE_DIR}/data/obs-plugins"

cp -a "${STAGE_DIR}/include/obs/." "${BUNDLE_DIR}/include/"
cp -a "${STAGE_DIR}/lib/libobs.so"* "${BUNDLE_DIR}/lib/"
cp -a "${STAGE_DIR}/lib/libobs-opengl.so"* "${BUNDLE_DIR}/lib/"

for dir in "${STAGE_DIR}/lib/obs-modules/core" "${STAGE_DIR}/lib/obs-modules/plugins" \
        "${STAGE_DIR}/lib/obs-plugins"; do
    if [[ -d "${dir}" ]]; then
        find "${dir}" -maxdepth 1 -name '*.so' -exec cp -a {} "${BUNDLE_DIR}/obs-plugins/" \;
    fi
done

for helper in obs-ffmpeg-mux obs-nvenc-test; do
    if [[ -x "${STAGE_DIR}/bin/${helper}" ]]; then
        cp -a "${STAGE_DIR}/bin/${helper}" "${BUNDLE_DIR}/bin/${helper}"
    fi
done

if [[ -d "${STAGE_DIR}/share/obs/libobs" ]]; then
    cp -a "${STAGE_DIR}/share/obs/libobs/." "${BUNDLE_DIR}/data/libobs/"
fi

for dir in "${STAGE_DIR}/share/obs/obs-modules/core" "${STAGE_DIR}/share/obs/obs-modules/plugins" \
        "${STAGE_DIR}/share/obs/obs-plugins"; do
    if [[ -d "${dir}" ]]; then
        cp -a "${dir}/." "${BUNDLE_DIR}/data/obs-plugins/"
    fi
done

ALLOWED_REGEX='^(linux-pipewire|linux-pulseaudio|linux-pipewire-audio|linux-capture|obs-ffmpeg|obs-x264|obs-nvenc)\.so$'
for so_path in "${BUNDLE_DIR}/obs-plugins/"*.so; do
    so_name="$(basename "${so_path}")"
    if [[ ! "${so_name}" =~ ${ALLOWED_REGEX} ]]; then
        echo "ERROR: Unexpected plugin in bundle: ${so_name}" >&2
        exit 1
    fi
done

echo "Installing bundle to ${PREFIX}..."
mkdir -p "$(dirname "${PREFIX}")"
rm -rf "${PREFIX}"
cp -a "${BUNDLE_DIR}" "${PREFIX}"

echo "Installed stripped headless libobs bundle to: ${PREFIX}"
echo "Libraries:"
ls -lh "${PREFIX}/lib"
echo "Plugins:"
ls -lh "${PREFIX}/obs-plugins"
echo "Helpers:"
ls -lh "${PREFIX}/bin"
