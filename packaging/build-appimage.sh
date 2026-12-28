#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_DIR="${REPO_ROOT}/build/appimage"
DIST_DIR="${REPO_ROOT}/dist"
LIBOBS_DIR="${REPO_ROOT}/third_party/libobs"
JOBS="$(nproc 2>/dev/null || echo 4)"
RUN_TESTS=1
RUN_SMOKE=1
KEEP_APPDIR=0
CONTAINER=0
OBS_VERSION_ARGS=()

PATCHELF_VERSION="0.19.3"
PATCHELF_URL="https://github.com/NixOS/patchelf/releases/download/${PATCHELF_VERSION}/patchelf-${PATCHELF_VERSION}-x86_64.tar.gz"
PATCHELF_SHA256="38861b171079e440b25ac86483284f690d0ee7921dba98b0c8fe04a9b0a11667"
RUNTIME_VERSION="20251108"
RUNTIME_URL="https://github.com/AppImage/type2-runtime/releases/download/${RUNTIME_VERSION}/runtime-x86_64"
RUNTIME_SHA256="2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"

usage() {
    cat <<EOF
Usage: $(basename "$0") [options]

  --build-dir DIR    CMake build directory (default: ${BUILD_DIR})
  --dist-dir DIR     Output directory (default: ${DIST_DIR})
  --libobs-dir DIR   Bundled libobs (default: ${LIBOBS_DIR})
  --obs-version TAG  OBS version if libobs has to be built (default: build-libobs-linux.sh's)
  --container        Build inside Debian 13 (docker or podman) for older distributions;
                     uses <build-dir>-container and OBS 32, which accepts Debian's FFmpeg 7
  --jobs N           Parallel build jobs (default: ${JOBS})
  --skip-tests       Do not run ctest
  --skip-smoke       Do not start the staged app and the AppImage
  --keep-appdir      Keep <build-dir>/AppDir afterwards
  -h, --help         Show this help

Requires: cmake ninja qt6 (base, declarative, multimedia, tools), mpv, ffmpeg,
layer-shell-qt, kwindowsystem, python3, squashfs-tools, curl.
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) BUILD_DIR="$(realpath -m "$2")"; shift 2 ;;
        --dist-dir) DIST_DIR="$(realpath -m "$2")"; shift 2 ;;
        --libobs-dir) LIBOBS_DIR="$(realpath -m "$2")"; shift 2 ;;
        --obs-version) OBS_VERSION_ARGS=(--obs-version "$2"); shift 2 ;;
        --container) CONTAINER=1; shift ;;
        --jobs) JOBS="$2"; shift 2 ;;
        --skip-tests) RUN_TESTS=0; shift ;;
        --skip-smoke) RUN_SMOKE=0; shift ;;
        --keep-appdir) KEEP_APPDIR=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 1 ;;
    esac
done

step() { printf '\n\033[32m==> %s\033[0m\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

if [[ ${CONTAINER} -eq 1 ]]; then
    ENGINE="$(command -v docker || command -v podman)" || die "--container needs docker or podman."
    BUILD_DIR+="-container"
    mkdir -p "${BUILD_DIR}" "${DIST_DIR}"
    USER_ARGS=(--user "$(id -u):$(id -g)")
    [[ "${ENGINE}" != *podman ]] || USER_ARGS+=(--userns keep-id)
    INNER=(--jobs "${JOBS}" --obs-version 32.2.2)
    [[ ${RUN_TESTS} -eq 1 ]] || INNER+=(--skip-tests)
    [[ ${RUN_SMOKE} -eq 1 ]] || INNER+=(--skip-smoke)
    [[ ${KEEP_APPDIR} -eq 0 ]] || INNER+=(--keep-appdir)
    step "Preparing the build container"
    "${ENGINE}" build -t fragman-appimage-build - < "${SCRIPT_DIR}/Dockerfile.appimage"
    exec "${ENGINE}" run --rm "${USER_ARGS[@]}" -e HOME=/tmp/fragman-home \
        -v "${REPO_ROOT}:/fragman-src:ro" \
        -v "${BUILD_DIR}:/fragman-build" \
        -v "${DIST_DIR}:/fragman-dist" \
        fragman-appimage-build /fragman-src/packaging/build-appimage.sh \
        --build-dir /fragman-build --dist-dir /fragman-dist \
        --libobs-dir /fragman-build/libobs "${INNER[@]}"
fi

for tool in cmake ninja python3 readelf objdump strip ldd curl sha256sum mksquashfs openssl; do
    command -v "${tool}" >/dev/null 2>&1 || die "Missing required tool: ${tool}"
done
[[ "$(uname -m)" == x86_64 ]] || die "Only x86_64 is supported."

APPDIR="${BUILD_DIR}/AppDir"
BIN="${APPDIR}/usr/bin"
LIB="${BIN}/lib"
TOOLS="${BUILD_DIR}/tools"
KWIN_PID=""
SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/csai.XXXXXX")"

our_pids() {
    local link exe
    for link in /proc/[0-9]*/exe; do
        exe="$(readlink "${link}" 2>/dev/null)" || continue
        if [[ "${exe}" == "${SCRATCH}"/*/usr/bin/Fragman || "${exe}" == "${BIN}/Fragman" ]]; then
            link="${link#/proc/}"
            echo "${link%/exe}"
        fi
    done
}

cleanup() {
    local pid
    stop_headless_wayland
    for pid in $(our_pids); do kill -KILL "${pid}" 2>/dev/null || true; done
    rm -rf "${SCRATCH}" 2>/dev/null || { sleep 1; rm -rf "${SCRATCH}" || true; }
    [[ ${KEEP_APPDIR} -eq 1 ]] || rm -rf "${APPDIR}"
}
trap cleanup EXIT

isolated() {
    local root="${SCRATCH}/$1"
    shift
    mkdir -p "${root}"/{home,config,data,cache,state,run,tmp}
    chmod 700 "${root}/run"
    env -i PATH=/usr/bin:/bin LANG=C.UTF-8 \
        HOME="${root}/home" XDG_CONFIG_HOME="${root}/config" XDG_DATA_HOME="${root}/data" \
        XDG_CACHE_HOME="${root}/cache" XDG_STATE_HOME="${root}/state" \
        XDG_RUNTIME_DIR="${root}/run" TMPDIR="${root}/tmp" \
        QT_QPA_PLATFORM=offscreen "$@"
}

start_headless_wayland() {
    command -v kwin_wayland >/dev/null 2>&1 || return 1
    isolated "$1" kwin_wayland --virtual --width 1280 --height 800 --no-lockscreen \
        --no-global-shortcuts --socket wayland-smoke >"${SCRATCH}/kwin.log" 2>&1 &
    KWIN_PID=$!
    local i
    for ((i = 0; i < 40; i++)); do
        [[ -S "${SCRATCH}/$1/run/wayland-smoke" ]] && return 0
        kill -0 "${KWIN_PID}" 2>/dev/null || break
        sleep 0.25
    done
    stop_headless_wayland
    return 1
}
stop_headless_wayland() {
    [[ -n "${KWIN_PID}" ]] || return 0
    kill "${KWIN_PID}" 2>/dev/null || true
    wait "${KWIN_PID}" 2>/dev/null || true
    KWIN_PID=""
}

fetch() {
    if [[ ! -f "$3" ]] || ! echo "$2  $3" | sha256sum --check --status; then
        curl -fsSL --retry 3 -o "$3.part" "$1"
        echo "$2  $3.part" | sha256sum --check --status || die "Checksum mismatch: $1"
        mv "$3.part" "$3"
    fi
}

step "Fetching pinned packaging tools"
mkdir -p "${TOOLS}/patchelf"
fetch "${PATCHELF_URL}" "${PATCHELF_SHA256}" "${TOOLS}/patchelf.tar.gz"
fetch "${RUNTIME_URL}" "${RUNTIME_SHA256}" "${TOOLS}/runtime-x86_64"
tar -xzf "${TOOLS}/patchelf.tar.gz" -C "${TOOLS}/patchelf" ./bin/patchelf
PATCHELF="${TOOLS}/patchelf/bin/patchelf"

if [[ ! -e "${LIBOBS_DIR}/lib/libobs.so" ]]; then
    step "Building bundled libobs (first run only)"
    "${SCRIPT_DIR}/build-libobs-linux.sh" --prefix "${LIBOBS_DIR}" --jobs "${JOBS}" "${OBS_VERSION_ARGS[@]}"
fi

step "Building (Release)"
cmake -S "${REPO_ROOT}" -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=ON \
    -DCMAKE_INSTALL_BINDIR=bin \
    -DCMAKE_INSTALL_DATADIR=share \
    -DFRAGMAN_LIBOBS_DIR="${LIBOBS_DIR}" \
    -DFRAGMAN_EMBED_LIBOBS_DIR=OFF
cmake --build "${BUILD_DIR}" -j"${JOBS}"
VERSION="$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "${BUILD_DIR}/CMakeCache.txt")"
[[ -n "${VERSION}" ]] || die "Could not read the project version."

if [[ ${RUN_TESTS} -eq 1 ]]; then
    step "Running tests"
    isolated ctest ctest --test-dir "${BUILD_DIR}" --output-on-failure
fi

step "Staging Fragman ${VERSION}"
rm -rf "${APPDIR}"
cmake --install "${BUILD_DIR}" --prefix "${APPDIR}/usr" --strip >/dev/null
rm -f "${LIB}/libobs.so" "${LIB}/libobs.so.0"

QMAKE="$(command -v qmake6 || echo /usr/lib/qt6/bin/qmake6)"
QT_PLUGINS="$("${QMAKE}" -query QT_INSTALL_PLUGINS)"
QT_QML="$("${QMAKE}" -query QT_INSTALL_QML)"
QT_TRANSLATIONS="$("${QMAKE}" -query QT_INSTALL_TRANSLATIONS)"
QT_BINS="$("${QMAKE}" -query QT_INSTALL_BINS)"
QT_LIBEXECS="$("${QMAKE}" -query QT_INSTALL_LIBEXECS)"

cat > "${BIN}/qt.conf" <<'EOF'
[Paths]
Prefix = .
Libraries = lib
Plugins = plugins
QmlImports = qml
Translations = translations
EOF

add_plugin() {
    if [[ -f "${QT_PLUGINS}/$2" ]]; then
        install -Dm755 "${QT_PLUGINS}/$2" "${BIN}/plugins/$2"
    elif [[ "$1" == required ]]; then
        die "Missing Qt plugin: $2"
    fi
}
if [[ -f "${QT_PLUGINS}/platforms/libqwayland.so" ]]; then
    add_plugin required platforms/libqwayland.so
else
    add_plugin required platforms/libqwayland-generic.so
    add_plugin required platforms/libqwayland-egl.so
fi
add_plugin required platforms/libqxcb.so
add_plugin required platforms/libqoffscreen.so
add_plugin required wayland-shell-integration/libxdg-shell.so
add_plugin required wayland-shell-integration/liblayer-shell.so
add_plugin required wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
add_plugin optional wayland-decoration-client/libbradient.so
add_plugin required xcbglintegrations/libqxcb-egl-integration.so
add_plugin optional xcbglintegrations/libqxcb-glx-integration.so
add_plugin optional platforminputcontexts/libcomposeplatforminputcontextplugin.so
add_plugin optional platforminputcontexts/libibusplatforminputcontextplugin.so
add_plugin optional platformthemes/libqxdgdesktopportal.so
add_plugin required tls/libqopensslbackend.so
add_plugin required imageformats/libqjpeg.so
add_plugin required imageformats/libqwebp.so
add_plugin optional kf6/kwindowsystem/KF6WindowSystemKWaylandPlugin.so
add_plugin optional kf6/kwindowsystem/KF6WindowSystemX11Plugin.so

"${QT_LIBEXECS}/qmlimportscanner" -rootPath "${REPO_ROOT}/src/ui" -importPath "${QT_QML}" \
    > "${SCRATCH}/qml-imports.json"
python3 -I - "${SCRATCH}/qml-imports.json" "${BIN}/qml" <<'EOF'
import json, os, shutil, sys
for module in json.load(open(sys.argv[1])):
    if module.get("type") != "module" or module["name"].startswith("Fragman"):
        continue
    if "path" not in module:
        sys.exit("QML module not found: " + module["name"])
    target = os.path.join(sys.argv[2], module["relativePath"])
    os.makedirs(target, exist_ok=True)
    for entry in os.scandir(module["path"]):
        if entry.is_file() and not entry.name.endswith(".qmltypes"):
            shutil.copy2(entry.path, target)
EOF

mkdir -p "${BIN}/translations"
QT_TR=()
for catalog in qtbase qtdeclarative qtmultimedia; do
    [[ -f "${QT_TRANSLATIONS}/${catalog}_tr.qm" ]] && QT_TR+=(-i "${QT_TRANSLATIONS}/${catalog}_tr.qm")
done
[[ ${#QT_TR[@]} -eq 0 ]] || "${QT_BINS}/lconvert" "${QT_TR[@]}" -o "${BIN}/translations/qt_tr.qm"

install -Dm755 "$(command -v ffmpeg)" "${BIN}/ffmpeg"

step "Collecting shared libraries"
HOST_LIBS='^(ld-linux.*|lib(c|m|mvec|dl|rt|pthread|resolv|util|anl|nsl|nss_.*|thread_db|BrokenLocale)|libstdc\+\+|libgcc_s|libGL|libEGL|libGLX|libOpenGL|libGLdispatch|libGLESv2|libgbm|libglapi|libdrm.*|libva|libva-.*|libwayland-(client|server|egl)|libpipewire-.*|libX11|libX11-xcb|libxcb|libxcb-dri[23]|libICE|libSM|libasound|libfontconfig|libfreetype|libharfbuzz|libfribidi|libexpat|libuuid|libz|libcom_err|libgpg-error|libusb-1\.0)\.so'

elf_files() {
    find "${APPDIR}/usr" -type f -print0 | while IFS= read -r -d '' f; do
        if [[ "$(head -c4 "${f}" | tr -d '\0')" == $'\x7fELF' ]]; then
            printf '%s\n' "${f}"
        fi
    done
}

SDL2="$(ldd "${BIN}/Fragman" | awk '$1 ~ /^libSDL2-/ {print $3}')"
if [[ -n "${SDL2}" ]] && grep -q 'libSDL3\.so\.0' "${SDL2}"; then
    install -Dm755 "$(dirname "${SDL2}")/libSDL3.so.0" "${LIB}/libSDL3.so.0"
fi

if ! ldd "${BIN}/plugins/tls/libqopensslbackend.so" | grep -q 'libssl\.so\.3'; then
    for name in libssl.so.3 libcrypto.so.3; do
        path="$(PATH="${PATH}:/sbin:/usr/sbin" ldconfig -p | awk -v name="${name}" '$1 == name && /x86-64/ && !found {print $NF; found = 1}')"
        install -Dm755 "${path}" "${LIB}/${name}"
    done
fi

declare -A RESOLVED=() DONE=()
QUEUE=()
while IFS= read -r f; do
    QUEUE+=("${f}")
    while read -r soname _ path _; do
        [[ "${path}" == /* ]] && : "${RESOLVED[${soname}]:=${path}}"
        [[ "${path}" == not ]] && die "$(basename "${f}") needs ${soname}, which is not installed"
    done < <(LD_LIBRARY_PATH="${LIB}" ldd "${f}" 2>/dev/null | grep ' => ')
done < <(elf_files)

while [[ ${#QUEUE[@]} -gt 0 ]]; do
    current="${QUEUE[0]}"
    QUEUE=("${QUEUE[@]:1}")
    while read -r soname; do
        if [[ "${soname}" == /* ]]; then
            RESOLVED[$(basename "${soname}")]="${soname}"
            "${PATCHELF}" --replace-needed "${soname}" "$(basename "${soname}")" "${current}"
            soname="$(basename "${soname}")"
        fi
        [[ -n "${DONE[${soname}]:-}" ]] && continue
        DONE[${soname}]=1
        [[ "${soname}" =~ ${HOST_LIBS} || -e "${LIB}/${soname}" ]] && continue
        source_path="${RESOLVED[${soname}]:-}"
        [[ -n "${source_path}" ]] || die "Unresolved library ${soname} (needed by ${current})"
        install -Dm755 "${source_path}" "${LIB}/${soname}"
        QUEUE+=("${LIB}/${soname}")
    done < <(readelf -dW "${current}" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
done

for f in "${LIB}"/libavutil.so.*; do
    if objdump -T "${f}" | grep 'UND.*vaMapBuffer2' >/dev/null; then
        cc -shared -fPIC -O2 -s -Wl,-soname,libfragman-va.so \
            -o "${LIB}/libfragman-va.so" "${SCRIPT_DIR}/va_compat.c" -ldl
        "${PATCHELF}" --add-needed libfragman-va.so "${f}"
    fi
done

if [[ -e "${LIB}/libSPIRV-Tools.so" ]]; then
    mv "${LIB}/libSPIRV-Tools.so" "${LIB}/libSPIRV-Tools-fragman.so"
    "${PATCHELF}" --set-soname libSPIRV-Tools-fragman.so "${LIB}/libSPIRV-Tools-fragman.so"
    for f in "${LIB}"/*.so*; do
        if readelf -dW "${f}" | grep 'NEEDED.*\[libSPIRV-Tools\.so\]' >/dev/null; then
            "${PATCHELF}" --replace-needed libSPIRV-Tools.so libSPIRV-Tools-fragman.so "${f}"
        fi
    done
fi

while IFS= read -r f; do
    rel="$(realpath --relative-to="$(dirname "${f}")" "${LIB}")"
    if [[ "${rel}" == . ]]; then rpath='$ORIGIN'; else rpath="\$ORIGIN/${rel}"; fi
    # Unlike a runpath, this one also wins over an LD_LIBRARY_PATH of Steam or conda.
    "${PATCHELF}" --force-rpath --set-rpath "${rpath}" "${f}"
done < <(elf_files)

step "Writing AppRun and metadata"
elf_files | xargs -d '\n' objdump -T 2>/dev/null | grep -oE '(GLIBC|GLIBCXX)_[0-9.]+' | sort -uV > "${SCRATCH}/symver"
NEED_GLIBC="$(sed -n 's/^GLIBC_//p' "${SCRATCH}/symver" | tail -n1)"
NEED_GLIBCXX="$(sed -n 's/^GLIBCXX_//p' "${SCRATCH}/symver" | tail -n1)"
NEED_AVX2=0
if command -v pacman >/dev/null 2>&1; then
    LC_ALL=C pacman -Qi qt6-base ffmpeg glib2 2>/dev/null | grep -E '^Architecture *: x86_64_v[34]' >/dev/null && NEED_AVX2=1
fi
sed -e "s/@NEED_GLIBC@/${NEED_GLIBC}/" -e "s/@NEED_AVX2@/${NEED_AVX2}/" "${SCRIPT_DIR}/AppRun" > "${APPDIR}/AppRun"
chmod 755 "${APPDIR}/AppRun"
cp "${APPDIR}/usr/share/applications/fragman.desktop" "${APPDIR}/fragman.desktop"
sed -i "s/^Version=1.0$/&\nX-AppImage-Version=${VERSION}/" "${APPDIR}/fragman.desktop"
cp "${REPO_ROOT}/assets/icons/fragman_256.png" "${APPDIR}/fragman.png"
ln -s fragman.png "${APPDIR}/.DirIcon"
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "${APPDIR}/fragman.desktop"
fi
if command -v appstreamcli >/dev/null 2>&1; then
    appstreamcli validate --no-net "${APPDIR}/usr/share/metainfo/fragman.metainfo.xml"
fi

step "Checking the bundle"
for required in Fragman ffmpeg obs-ffmpeg-mux obs-nvenc-test qt.conf lib/libobs.so.30 lib/libobs-opengl.so \
        obs-plugins/linux-pipewire.so obs-plugins/linux-pulseaudio.so obs-plugins/obs-ffmpeg.so \
        obs-plugins/obs-x264.so obs-plugins/obs-nvenc.so lib/libssl.so.3 lib/libcrypto.so.3 data/libobs/default.effect translations/qt_tr.qm; do
    [[ -e "${BIN}/${required}" ]] || die "Staged bundle is missing ${required}"
done
for forbidden in "${REPO_ROOT}" "${BUILD_DIR}" "${HOME}/"; do
    if leaked="$(grep -rlF -- "${forbidden}" "${APPDIR}")"; then
        die "Build-machine path ${forbidden} leaked into: ${leaked}"
    fi
done
while IFS= read -r f; do
    env_args=(-u LD_LIBRARY_PATH)
    [[ "${f}" == *.so* ]] && env_args=("LD_LIBRARY_PATH=${LIB}")
    while read -r soname _ path _; do
        [[ "${path}" == not ]] && die "${f#"${APPDIR}"/}: ${soname} not found"
        if [[ -e "${LIB}/${soname}" && "$(readlink -f "${path}")" != "${LIB}/"* ]]; then
            die "${f#"${APPDIR}"/}: ${soname} resolves to ${path} instead of the bundle"
        fi
    done < <(env "${env_args[@]}" ldd "${f}" 2>/dev/null | grep ' => ')
done < <(elf_files)
echo "  $(elf_files | wc -l) ELF files, all dependencies resolved"

SMOKE_EXPECT=(libqoffscreen.so)

smoke() {
    local label="$1" log pid="" maps out code=0 launcher i
    shift
    log="${SCRATCH}/${label}.log"
    out="$(isolated "${label}" "$@" --version)" || die "${label}: --version failed: ${out}"
    [[ "${out}" == Fragman* ]] || die "${label}: unexpected --version output: ${out}"
    echo "  ${label}: ${out}"
    [[ "${out}" == "Fragman ${VERSION}" ]] || echo "  WARNING: --version does not report ${VERSION}" >&2
    isolated "${label}" "$@" --help >/dev/null || die "${label}: --help failed"

    isolated "${label}" "$@" --show >"${log}" 2>&1 &
    launcher=$!
    for ((i = 0; i < 40; i++)); do
        sleep 0.5
        pid="$(our_pids | sed -n 1p)"
        [[ -n "${pid}" ]] && grep -q 'libqquicklayoutsplugin' "/proc/${pid}/maps" 2>/dev/null && break
    done
    sleep 4
    if [[ -z "${pid}" || ! -d "/proc/${pid}" ]]; then
        cat "${log}" >&2
        die "${label}: Fragman is not running"
    fi
    maps="$(awk '$6 ~ /^\// {print $6}' "/proc/${pid}/maps" | sort -u)"
    kill -TERM "${pid}"
    for ((i = 0; i < 30; i++)); do [[ -d "/proc/${pid}" ]] || break; sleep 0.5; done
    [[ ! -d "/proc/${pid}" ]] || { cat "${log}" >&2; die "${label}: did not stop within 15 s of SIGTERM"; }
    wait "${launcher}" || code=$?
    [[ ${code} -eq 0 ]] || { cat "${log}" >&2; die "${label}: exit code ${code}"; }

    if grep -nE 'is not installed|Cannot load library|failed to load component|Failed to load Fragman.UI|Could not (find|load) the Qt|ReferenceError|TypeError|failed to open plugin|obs_init_module failed' "${log}"; then
        die "${label}: load errors in the log above"
    fi
    local needed path name
    for needed in libQt6Core.so.6 libQt6Quick.so.6 libobs.so.30 libmpv.so.2 \
            libqtquickcontrols2basicstyleplugin.so libqquicklayoutsplugin.so "${SMOKE_EXPECT[@]}"; do
        grep -q "/usr/bin/.*/${needed}\$" <<<"${maps}" || die "${label}: ${needed} was not loaded from the bundle"
    done
    while IFS= read -r path; do
        name="$(basename "${path}")"
        case "${path}" in
            "${SCRATCH}"/*|"${BIN}"/*) continue ;;
            "${REPO_ROOT}"/*) die "${label}: loaded ${path} from the repository" ;;
            */qt6/*|*/libQt6*|*obs-plugins*) die "${label}: loaded host file ${path}" ;;
        esac
        [[ ! -e "${LIB}/${name}" ]] || die "${label}: loaded ${path} although it is bundled"
    done <<<"${maps}"
    echo "  ${label}: ran, $(grep -c "/usr/bin/" <<<"${maps}") files from the bundle, $(grep -cE '^/(usr/)?lib.*\.so' <<<"${maps}") host libraries, clean exit"
}

if [[ ${RUN_SMOKE} -eq 1 ]]; then
    step "Smoke test: staged AppDir"
    smoke staged "${APPDIR}/AppRun"
    if start_headless_wayland wayland; then
        SMOKE_EXPECT=(libqwayland.so libxdg-shell.so libqt-plugin-wayland-egl.so
            obs-ffmpeg.so obs-x264.so linux-pulseaudio.so)
        smoke wayland env QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=wayland-smoke "${APPDIR}/AppRun"
        SMOKE_EXPECT=(libqoffscreen.so)
        stop_headless_wayland
    else
        echo "  no headless kwin_wayland here; the Wayland start was not tested"
    fi
    isolated ffmpeg "${BIN}/ffmpeg" -v error -f lavfi -i testsrc=d=0.2 -c:v libx264 -f null - \
        || die "Bundled ffmpeg does not work"
fi

step "Size of the staged files"
du -sh --apparent-size "${APPDIR}" | awk '{print "  total " $1}'
(cd "${BIN}" && du -sk --apparent-size -- * | sort -rn | awk '{printf "  %8.1f MB  %s\n", $1/1024, $2}')
echo "  largest libraries:"
(cd "${LIB}" && du -kL --apparent-size -- * | sort -rn | awk 'NR <= 15 {printf "  %8.1f MB  %s\n", $1/1024, $2}')

step "Creating the AppImage"
mkdir -p "${DIST_DIR}"
OUTPUT="${DIST_DIR}/Fragman-${VERSION}-x86_64.AppImage"
mksquashfs "${APPDIR}" "${SCRATCH}/app.squashfs" -root-owned -noappend -no-xattrs -no-progress \
    -b 1M -comp zstd -Xcompression-level 19 >"${SCRATCH}/mksquashfs.log" 2>&1 \
    || { cat "${SCRATCH}/mksquashfs.log" >&2; die "mksquashfs failed"; }
cat "${TOOLS}/runtime-x86_64" "${SCRATCH}/app.squashfs" > "${SCRATCH}/out.AppImage"
rm "${SCRATCH}/app.squashfs"
chmod 755 "${SCRATCH}/out.AppImage"

if [[ ${RUN_SMOKE} -eq 1 ]]; then
    step "Smoke test: AppImage"
    if [[ -e /dev/fuse ]] && { command -v fusermount3 || command -v fusermount; } >/dev/null 2>&1; then
        smoke appimage "${SCRATCH}/out.AppImage"
    else
        echo "  FUSE is not available here; only the extracting mode is tested"
    fi
    smoke extracted "${SCRATCH}/out.AppImage" --appimage-extract-and-run

    step "Testing automatic updates"
    APPIMAGE_EXTRACT_AND_RUN=1 "${SCRIPT_DIR}/test-update.sh" \
        "${SCRATCH}/out.AppImage" "${VERSION}" "${BUILD_DIR}/make_update" "${TOOLS}/runtime-x86_64" \
        "$(sed -n 's/^FRAGMAN_UPDATE_PUBLIC_KEY:STRING=//p' "${BUILD_DIR}/CMakeCache.txt")"
fi
mv -f "${SCRATCH}/out.AppImage" "${OUTPUT}"
"${BUILD_DIR}/make_update" "${OUTPUT}" "${VERSION}" "${DIST_DIR}/update-linux-x86_64.json"

printf '\n\033[32mDone: %s (%s)\033[0m\n' "${OUTPUT}" "$(du -h --apparent-size "${OUTPUT}" | cut -f1)"
echo "Needs glibc >= ${NEED_GLIBC}, libstdc++ with GLIBCXX_${NEED_GLIBCXX}$([[ ${NEED_AVX2} -eq 1 ]] && echo ", CPU with AVX2 (x86-64-v3)")"
