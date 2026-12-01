#!/usr/bin/env bash
#
# prune-windows-payload.sh — delete DLLs nothing in the payload can load.
#
# The Windows package copies two whole prefixes (GStreamer's bin and Qt's bin),
# which drags in unrelated libraries from the same MSYS2 environment: llama.cpp,
# openblas, python, Qt6Designer. Nothing imports them, so they are dead weight.
#
# Roots are the executable and every plugin we ship (platforms, gstreamer-1.0);
# a DLL survives only if some root reaches it through its import table. Files
# outside a plugin directory are never roots, so an unreferenced dependency is
# removed rather than kept "just in case".
#
# Usage: prune-windows-payload.sh <payload-dir>   (the dir holding bin/)
set -euo pipefail

PAYLOAD="${1:?usage: prune-windows-payload.sh <payload-dir>}"
command -v objdump >/dev/null || { echo "objdump not found" >&2; exit 2; }

BIN="${PAYLOAD}/bin"
[ -d "${BIN}" ] || { echo "no bin/ under ${PAYLOAD}" >&2; exit 2; }

# Roots: the exe plus every plugin we ship.
roots=()
[ -f "${BIN}/open-broadcast-encoder.exe" ] && roots+=("${BIN}/open-broadcast-encoder.exe")
for dir in "${BIN}/platforms" "${PAYLOAD}/lib/gstreamer-1.0"; do
    [ -d "${dir}" ] || continue
    while IFS= read -r f; do roots+=("$f"); done < <(find "${dir}" -name '*.dll')
done

# Index every DLL we ship, by lower-case basename (Windows is case-insensitive).
declare -A avail=()
while IFS= read -r f; do avail["$(basename "${f}" | tr 'A-Z' 'a-z')"]="$f"; done \
    < <(find "${PAYLOAD}" -name '*.dll')

declare -A seen=()
queue=("${roots[@]}")
while [ "${#queue[@]}" -gt 0 ]; do
    cur="${queue[0]}"
    queue=("${queue[@]:1}")
    while IFS= read -r dep; do
        key="$(printf '%s' "${dep}" | tr 'A-Z' 'a-z')"
        [ -n "${seen[${key}]:-}" ] && continue
        [ -n "${avail[${key}]:-}" ] || continue
        seen["${key}"]=1
        queue+=("${avail[${key}]}")
    done < <(objdump -p "${cur}" 2>/dev/null | sed -n 's/.*DLL Name:[[:space:]]*//p')
done

removed=0
freed=0
# Qt loads these by name at runtime rather than through an import table, so the
# closure cannot see them: software OpenGL, ANGLE and the D3D shader compiler.
is_runtime_loaded() {
    case "$(printf '%s' "$1" | tr 'A-Z' 'a-z')" in
        opengl32sw.dll|libegl.dll|libglesv2.dll|d3dcompiler_*.dll| \
        dxcompiler.dll|dxil.dll|libqt6*network*.dll) return 0 ;;
    esac
    return 1
}
while IFS= read -r f; do
    key="$(basename "${f}" | tr 'A-Z' 'a-z')"
    [ -n "${seen[${key}]:-}" ] && continue
    is_runtime_loaded "$(basename "${f}")" && continue
    size=$(stat -c %s "${f}" 2>/dev/null || echo 0)
    rm -f "${f}"
    removed=$((removed + 1))
    freed=$((freed + size))
done < <(find "${BIN}" -maxdepth 1 -name '*.dll')

echo "pruned ${removed} unreachable DLLs, $(awk -v b="${freed}" 'BEGIN{printf "%.0f", b/1048576}') MB"
