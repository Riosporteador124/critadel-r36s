#!/bin/bash
set -euo pipefail
port=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
cd -- "$port"
mkdir -p reports userdata shaders
exec 9>"/tmp/portlandia-session-${port##*/}.lock"
if command -v flock >/dev/null 2>&1; then flock -n 9 2>/dev/null || exit 0; fi
exec > reports/ports.log 2>&1
[[ $(uname -m) == aarch64 ]] || { echo 'Este adaptador requiere Linux AArch64.'; exit 4; }
source "$port/compat/portcompat.sh"
portcompat_detect
portcompat_load_control N
portcompat_controls /opt/inttools/gamecontrollerdb.txt
portcompat_apply_backends
if [[ -r $port/memory-reserve.sh ]]; then source "$port/memory-reserve.sh"; fi
firmware_graphics_dir=
restore=0
child=
clock_guard_pid=
clocks_started=0
_cp_priv() {
    if declare -F portcompat_priv >/dev/null 2>&1; then
        portcompat_priv "$@"
    elif [[ $(id -u) == 0 ]]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo -n "$@"
    else
        return 1
    fi
}
cleanup() {
    if [[ -n $child ]]; then kill -TERM "$child" 2>/dev/null || true; wait "$child" || true; fi
    if [[ -n $clock_guard_pid ]]; then kill -TERM "$clock_guard_pid" 2>/dev/null || true; wait "$clock_guard_pid" || true; fi
    if [[ $clocks_started == 1 && -r $port/port_clocks.py ]] && command -v python3 >/dev/null 2>&1; then
        _cp_priv python3 -B "$port/port_clocks.py" restore >/dev/null 2>&1 || true
    fi
    if declare -F fanatico_memory_stop >/dev/null 2>&1; then fanatico_memory_stop || true; fi
    if [[ $firmware_graphics_dir == /tmp/portlandia-graphics.* ]]; then
        rm -f -- "$firmware_graphics_dir/libEGL.so.1" "$firmware_graphics_dir/libGLESv2.so.2" \
            "$firmware_graphics_dir/libgbm.so.1" "$firmware_graphics_dir/libMali.so"
        rmdir -- "$firmware_graphics_dir" || true
    fi
    portcompat_finish
    [[ $restore != 1 ]] || _cp_priv systemctl start emulationstation.service || true
}
trap cleanup EXIT
trap 'exit 143' INT TERM HUP
if [[ ${PORTLANDIA_STOP_ES:-auto} != 0 ]] && portcompat_is_r36_validated &&
   command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet emulationstation.service 2>/dev/null; then
    _cp_priv systemctl stop emulationstation.service && restore=1 || true
fi
cr_egl_driver=${SDL_VIDEO_EGL_DRIVER:-}
cr_gl_driver=${SDL_VIDEO_GL_DRIVER:-}
unset LD_PRELOAD LD_LIBRARY_PATH PYTHONHOME PYTHONPATH
if [[ -r $port/compat/native-graphics.sh ]]; then source "$port/compat/native-graphics.sh"; fi
if [[ -r $port/preflight.sh ]]; then source "$port/preflight.sh"; fi
export PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1
[[ ! -r /etc/ssl/certs/ca-certificates.crt ]] || export SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt
python="$port/console-preparer/python/bin/python3.12"
loader="$port/runtime/ld-linux-aarch64.so.1"
run_python() {
    PYTHONHOME="$port/console-preparer/python" PYTHONPATH="$port:$port/console-preparer/python/lib/python3.12/site-packages" \
        "$loader" --library-path "$port/console-preparer/python/lib:$port/runtime/lib" "$python" -B -s "$port/preparar.py" --root "$port" "$@"
}
check_python() {
    if command -v python3 >/dev/null 2>&1; then
        python3 -B -s "$port/preparar.py" --root "$port" --check && return 0
    fi
    run_python --check
}
_cp_data_sig() {
    [[ ! -L "$port/game" ]] || return 1
    [[ -f "$port/game/installed.json" && -f "$port/game/game.apk" && -f "$port/game/gmloader.json" ]] || return 1
    [[ ! -e "$port/.source-cleanup.pending.json" && ! -e "$port/reports/.source-cleanup.pending.json" && \
       ! -e "$port/game/.source-cleanup.pending.json" && ! -e "$port/gamedata/.source-cleanup.pending.json" ]] || return 1
    stat -c '%n:%s:%Y' \
        "$port/tools/inputs.json" "$port/game/installed.json" "$port/game/game.apk" "$port/game/gmloader.json" \
        "$port/game/lib/arm64-v8a/libc++_shared.so" "$port/game/lib/arm64-v8a/libcompiler_rt.so" \
        "$port/game/lib/arm64-v8a/libm.so" "$port/game/lib/arm64-v8a/liboboe.so" 2>/dev/null
}
fast_ready_check() {
    local stamp="$port/reports/.ready.stamp" sig
    [[ -f "$stamp" ]] || return 1
    sig=$(_cp_data_sig) || return 1
    [[ "$sig" == "$(<"$stamp")" ]]
}
save_ready_stamp() {
    local sig
    sig=$(_cp_data_sig) && printf '%s' "$sig" > "$port/reports/.ready.stamp" || rm -f -- "$port/reports/.ready.stamp"
}
if ! fast_ready_check; then
    if check_python; then
        save_ready_stamp
    else
        rm -f -- "$port/reports/.ready.stamp"
        status="$port/reports/install.status"
        export DANI_PREP_STATUS="$status"
        printf '1\nCOMPROBANDO ARCHIVOS ORIGINALES\nSELECT Y START PARA CANCELAR\n0\n' > "$status"
        if [[ -r "$port/preparador.sha256" ]]; then sha256sum --quiet -c "$port/preparador.sha256" || exit 4; fi
        PYTHONHOME="$port/console-preparer/python" PYTHONPATH="$port:$port/console-preparer/python/lib/python3.12/site-packages" \
            "$loader" --library-path "$port/console-preparer/python/lib:$port/runtime/lib" "$python" -B -s "$port/preparar.py" --root "$port" \
            > "$port/reports/instalacion.log" 2>&1 &
        child=$!
        if ! "$port/console-preparer/progress" "$status" "$child" 'Critadel PC'; then
            kill -TERM "$child" 2>/dev/null || true
            wait "$child" || true
            child=
            exit 2
        fi
        wait "$child" || { child=; exit 2; }
        child=
        check_python || exit 4
        save_ready_stamp
    fi
fi
unset PYTHONHOME PYTHONPATH DANI_PREP_STATUS
ulimit -c 0
if [[ -r $port/port_clocks.py ]] && command -v python3 >/dev/null 2>&1; then
    _cp_priv python3 -B "$port/port_clocks.py" start 9>&- && clocks_started=1 || true
fi
if declare -F fanatico_memory_start >/dev/null 2>&1; then
    fanatico_memory_start || true
fi
source "$port/compat/portlibs.sh" || exit 4
portlibs_select "$port" "$port/gmloadernext.aarch64" || exit 4
portcompat_before_exec "$port/gmloadernext.aarch64" || true
if [[ -n $firmware_graphics_dir ]]; then
    if [[ -n $cr_egl_driver ]]; then export SDL_VIDEO_EGL_DRIVER="$cr_egl_driver"; else unset SDL_VIDEO_EGL_DRIVER; fi
    if [[ -n $cr_gl_driver ]]; then export SDL_VIDEO_GL_DRIVER="$cr_gl_driver"; else unset SDL_VIDEO_GL_DRIVER; fi
fi
export HOME="$port/userdata"
export XDG_CONFIG_HOME="$port/userdata/.config"
export XDG_DATA_HOME="$port/userdata/.local/share"
export SDL_GAMECONTROLLER_USE_BUTTON_LABELS=0
export MALLOC_ARENA_MAX=2
cd -- "$port/game"
run_game_once() {
    if command -v setarch >/dev/null 2>&1; then
        LD_PRELOAD="$port/libcritadel.so" setarch "$(uname -m)" -R "${PORTLIBS_RUN[@]}" -c "$port/game/gmloader.json" 9>&- 12>&- &
    else
        LD_PRELOAD="$port/libcritadel.so" "${PORTLIBS_RUN[@]}" -c "$port/game/gmloader.json" 9>&- 12>&- &
    fi
    child=$!
    if [[ $clocks_started == 1 && -r $port/port_clocks.py ]] && command -v python3 >/dev/null 2>&1; then
        if [[ -n $clock_guard_pid ]]; then kill -TERM "$clock_guard_pid" 2>/dev/null || true; wait "$clock_guard_pid" || true; fi
        _cp_priv python3 -B "$port/port_clocks.py" guard "$child" 9>&- 12>&- &
        clock_guard_pid=$!
    fi
    result=0
    wait "$child" || result=$?
    child=
}
t_start=$SECONDS
run_game_once
if [[ $result -eq 134 && $((SECONDS - t_start)) -lt 4 ]]; then
    printf 'CRITADEL_EARLY_RETRY=1\n'
    run_game_once
fi
printf 'CRITADEL_EXIT=%s\n' "$result"
exit "$result"
