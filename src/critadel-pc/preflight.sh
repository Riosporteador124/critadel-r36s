#!/bin/bash
source "$port/compat/portlibs.sh" || exit 4
error=
if [[ $(uname -m) != aarch64 ]]; then
    error='ESTE ADAPTADOR REQUIERE LINUX AARCH64'
elif ! portlibs_select "$port" "$port/gmloadernext.aarch64" >"$port/reports/dependencias.log" 2>&1; then
    error='REVISA REPORTS DEPENDENCIAS LOG'
fi
if [[ -n $error ]]; then
    printf '0\nFIRMWARE SIN LAS DEPENDENCIAS NECESARIAS\n%s\n-1\n' "$error" > "$port/reports/preflight.status"
    "$port/console-preparer/progress" "$port/reports/preflight.status" 0 'CRITADEL PC' || true
    exit 4
fi
