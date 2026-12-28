#!/usr/bin/env bash
# Runs a finished AppImage through a working and a broken update. Later versions
# are made by repacking it, and a local server stands in for GitHub. The address
# and the key are part of the program, so the copies get others of the same length.
set -euo pipefail

if [[ $# -ne 5 ]]; then
    echo "Usage: $(basename "$0") <AppImage> <version> <make_update> <runtime> <public key>" >&2
    exit 1
fi
IMAGE="$(realpath "$1")"
VERSION="$2"
MAKE_UPDATE="$(realpath "$3")"
RUNTIME="$(realpath "$4")"
KEY="$5"
# Same length as the real version, so that it can be replaced in the binary.
GOOD="$(printf '%s' "${VERSION}" | tr '0-9' '8')"
BROKEN="$(printf '%s' "${VERSION}" | tr '0-9' '9')"
PORT=18765
RELEASES="https://github.com/Crystalled/Fragman/releases"
MISSING="https://github.com/Crystalled/Fragman/releasez"
LOCAL="http://127.0.0.1:${PORT}/"
while [[ ${#LOCAL} -lt ${#RELEASES} ]]; do LOCAL+="r"; done

WORK="$(mktemp -d "${TMPDIR:-/tmp}/csup.XXXXXX")"
APP="${WORK}/apps/Fragman.AppImage"
STATE="${WORK}/apps/.clipstudio-update"
SERVER_PID=""

die() {
    echo "ERROR: $*" >&2
    tail -n 60 "${WORK}"/*.log >&2 || true
    exit 1
}
app_pids() {
    local link exe
    for link in /proc/[0-9]*/exe; do
        exe="$(readlink "${link}" 2>/dev/null)" || continue
        if [[ "${exe}" == "${WORK}"/*/usr/bin/Fragman* ]]; then
            link="${link#/proc/}"
            echo "${link%/exe}"
        fi
    done
}
stop_app() {
    local pid i
    for pid in $(app_pids); do kill -TERM "${pid}" 2>/dev/null || true; done
    for ((i = 0; i < 40; i++)); do
        [[ -n "$(app_pids)" ]] || return 0
        sleep 0.5
    done
    die "Fragman did not stop"
}
cleanup() {
    local pid
    [[ -z "${SERVER_PID}" ]] || kill "${SERVER_PID}" 2>/dev/null || true
    for pid in $(app_pids); do kill -KILL "${pid}" 2>/dev/null || true; done
    sleep 1
    rm -rf "${WORK}" 2>/dev/null || true
}
trap cleanup EXIT

run_app() {
    local log="$1"
    shift
    env -i PATH=/usr/bin:/bin LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen \
        HOME="${WORK}/home" XDG_RUNTIME_DIR="${WORK}/run" TMPDIR="${WORK}/tmp" \
        ${APPIMAGE_EXTRACT_AND_RUN:+APPIMAGE_EXTRACT_AND_RUN=1} \
        "${APP}" "$@" >"${WORK}/${log}.log" 2>&1 &
}
wait_for() {
    local seconds="$1" i
    shift
    for ((i = 0; i < seconds * 2; i++)); do
        "$@" && return 0
        sleep 0.5
    done
    return 1
}
installed_version() {
    env -i PATH=/usr/bin:/bin LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen HOME="${WORK}/home" TMPDIR="${WORK}/tmp" \
        ${APPIMAGE_EXTRACT_AND_RUN:+APPIMAGE_EXTRACT_AND_RUN=1} "${APP}" --version
}
app_log() { find "${WORK}/home" -name fragman.log -exec cat {} +; }
check_reported() { app_log | grep -q 'Updater: Error transferring https://github.com.*server replied'; }
update_ready() { [[ -f "${STATE}/ready.json" ]]; }
staging_gone() { [[ ! -e "${STATE}" ]]; }
update_failed() { [[ -f "${STATE}/failed" ]]; }

pack() {
    mksquashfs "${WORK}/squashfs-root" "${WORK}/app.squashfs" -root-owned -noappend -no-xattrs -no-progress \
        -b 1M -comp zstd -Xcompression-level 3 >/dev/null
    cat "${RUNTIME}" "${WORK}/app.squashfs" > "$1"
    rm "${WORK}/app.squashfs"
    chmod 755 "$1"
}
publish() {
    local version="$1" dir="${WORK}/www/download/v$1" manifest="${WORK}/www/latest/download/update-linux-x86_64.json"
    mkdir -p "${dir}" "${WORK}/www/latest/download"
    pack "${dir}/Fragman-x86_64.AppImage"
    "${MAKE_UPDATE}" "${dir}/Fragman-x86_64.AppImage" "${version}" "${manifest}"
    "$(dirname "$0")/sign-update.sh" "${WORK}/key.pem" "${manifest}"
    mv "${manifest}.sig" "${dir}/"
}
replace() {
    python3 -I - "${WORK}/squashfs-root/usr/bin/Fragman" "$1" "$2" <<'EOF'
import sys
path, old, new = sys.argv[1:]
data = open(path, "rb").read()
for encoding in ("ascii", "utf-16-le"):
    data = data.replace(old.encode(encoding), new.encode(encoding))
if len(old) != len(new) or new.encode() not in data and new.encode("utf-16-le") not in data:
    sys.exit("cannot replace " + old)
open(path, "wb").write(data)
EOF
}

mkdir -p "${WORK}"/{apps,home,run,tmp,www}
chmod 700 "${WORK}/run"
(cd "${WORK}" && TMPDIR="${WORK}/tmp" "${IMAGE}" --appimage-extract >/dev/null)
openssl genpkey -algorithm ed25519 -out "${WORK}/key.pem"
replace "${KEY}" "$(openssl pkey -in "${WORK}/key.pem" -pubout -outform DER | tail -c 32 | base64)"
replace "${RELEASES}" "${MISSING}"
pack "${APP}"

cat > "${WORK}/server.py" <<'EOF'
import http.server, os, re, sys

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        path = os.path.join(sys.argv[1], self.path.lstrip("/").lstrip("r").lstrip("/"))
        if not os.path.isfile(path):
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        data = open(path, "rb").read()
        match = re.match(r"bytes=(\d+)-(\d+)", self.headers.get("Range", ""))
        if match:
            data = data[int(match[1]):int(match[2]) + 1]
            with open(os.path.join(sys.argv[1], "served"), "a") as log:
                log.write(f"{len(data)}\n")
        self.send_response(206 if match else 200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass

http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[2])), Handler).serve_forever()
EOF
python3 -I "${WORK}/server.py" "${WORK}/www" "${PORT}" &
SERVER_PID=$!

# A missing release still proves that encrypted connections work.
run_app tls
wait_for 100 check_reported || { app_log >&2; die "no answer from GitHub over HTTPS"; }
stop_app
echo "  HTTPS works"

replace "${MISSING}" "${LOCAL}"
pack "${APP}"
replace "${VERSION}" "${GOOD}"
publish "${GOOD}"
run_app download
wait_for 120 update_ready || { app_log >&2; die "the update was not downloaded"; }
stop_app
[[ "$(installed_version)" == "Fragman ${VERSION}" ]] || die "the update was applied too early"
echo "  downloaded $(awk '{s += $1} END {printf "%.1f", s / 1e6}' "${WORK}/www/served") MB of $(du -m "${APP}" | cut -f1) MB"

run_app apply
wait_for 90 staging_gone || { ls -R "${STATE}" >&2; app_log >&2; die "the update was not completed"; }
[[ -n "$(app_pids)" ]] || die "the new version is not running"
stop_app
[[ "$(installed_version)" == "Fragman ${GOOD}" ]] || die "the update was not applied"
echo "  updated to ${GOOD}"

replace "${GOOD}" "${BROKEN}"
printf '#!/bin/sh\nexit 1\n' > "${WORK}/squashfs-root/AppRun"
publish "${BROKEN}"
run_app download-broken
wait_for 120 update_ready || die "the broken update was not downloaded"
stop_app
run_app rollback
wait_for 60 update_failed || die "the broken update was not rolled back"
sleep 5
[[ -n "$(app_pids)" ]] || die "the old version is not running after the rollback"
stop_app
[[ "$(installed_version)" == "Fragman ${GOOD}" ]] || die "the old version was not restored"
echo "  rolled back a version that does not start"
