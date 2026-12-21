#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Stage MSYS2 dependencies for a fresh directory of trusted PE images.
# Run from the checkout before making the ZIP or installer. Discard the
# staging directory on failure. No package is downloaded or installed.

set -eu
export LC_ALL=C
unset CDPATH

fail() {
    printf 'Windows runtime: %s\n' "$1" >&2
    exit 1
}

[ "$#" -eq 1 ] || fail 'expected a staging directory'
case ${MSYSTEM-} in
    CLANG64) prefix=/clang64 ;;
    UCRT64) prefix=/ucrt64 ;;
    MINGW32) prefix=/mingw32 ;;
    *) fail 'unsupported MSYS2 environment' ;;
esac
[ "${MINGW_PREFIX-}" = "$prefix" ] || fail 'inconsistent toolchain prefix'
PATH="/usr/bin:$prefix/bin"
export PATH
stage=$(realpath -e -- "$1")
[ -d "$stage" ] || fail 'invalid staging directory'
[ ! -L "$1" ] || fail 'staging directory is a link'
[ -s "$stage/i2pd.exe" ] || fail 'missing router'
[ -s "$stage/i2pd-tui.exe" ] || fail 'missing TUI'
windows=$(cygpath -u -W)
system=$(cygpath -u -S)
winpath="$system:$windows"
windows_lower=$(printf '%s' "$windows" | tr '[:upper:]' '[:lower:]')
system_lower=$(printf '%s' "$system" | tr '[:upper:]' '[:lower:]')
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
tmp=$(realpath -e -- "$tmp")
cd "$tmp"

# Collect every executable before introducing any DLL into the loader
# search path. Both layouts are supported: flat install and ZIP tools.
find "$stage" -iname '*.dll' -print > existing
[ ! -s existing ] || fail 'stale DLL in staging directory'
find "$stage" -iname '*.exe' -print > images
while IFS= read -r image; do
    [ -f "$image" ] || fail 'invalid executable'
    [ ! -L "$image" ] || fail 'executable is a link'
    [ -s "$image" ] || fail 'empty executable'
    case ${image%/*} in
        "$stage"|"$stage/tools_x32"|"$stage/tools_x64") ;;
        *) fail 'unexpected executable location' ;;
    esac
done < images
licenses="$stage/runtime-licenses"
mkdir -- "$licenses"

# MSYS2 ldd reports the loaded graph, including indirect imports. Parse
# the entire record so "not found" and unfamiliar output fail closed.
# Keep the working directory empty of loadable libraries for both runs.
resolve_images() {
    : > resolved
    while IFS= read -r image; do
        PATH="$1" /usr/bin/timeout 30 /usr/bin/ldd.exe "$image" > report 2>&1
        [ -s report ] || fail 'empty loader report'
        sed -E 's/\r$//;s/^[[:space:]]*[^[:space:]]+ => (\/.*) \(0x[[:xdigit:]]+\)$/\1/' report >> resolved
    done < images
    sort -u resolved > unique
    : > runtime
    while IFS= read -r path; do
        case $path in
            /*.[dD][lL][lL]) ;;
            *) fail 'unresolved or malformed loader entry' ;;
        esac
        [ -f "$path" ] || fail 'invalid runtime file'
        [ ! -L "$path" ] || fail 'runtime file is a link'
        dir=${path%/*}
        # ldd preserves the mixed-case spelling of system directories.
        folded=$(printf '%s' "$dir" | tr '[:upper:]' '[:lower:]')
        case $folded in
            "$system_lower"|"$windows_lower/syswow64") continue ;;
        esac
        case $dir in
            "$prefix/bin") [ "$2" = source ] || fail 'runtime still depends on MSYS2' ;;
            "$stage"|"$stage/tools_x32"|"$stage/tools_x64")
                [ "$2" = staged ] || fail 'unexpected local dependency' ;;
            *) fail 'DLL outside approved loader roots' ;;
        esac
        printf '%s\n' "$path" >> runtime
    done < unique
    [ -s runtime ] || fail 'no external runtime identified'
}

copy_verified() {
    original=$(sha256sum -- "$1")
    cp -- "$1" "$2"
    copy=$(sha256sum -- "$2")
    [ "${original%% *}" = "${copy%% *}" ] || fail 'runtime copy digest mismatch'
}

resolve_images "$prefix/bin:$winpath" source
while IFS= read -r path; do
    [ "$(realpath -e -- "${path%/*}")" = "$prefix/bin" ] || fail 'foreign runtime prefix'
    dll=${path##*/}
    case $dll in
        *[!A-Za-z0-9._+-]*) fail 'unexpected DLL name' ;;
    esac
    package=$(pacman -Qqo -- "$path")
    case $package in
        *[!a-zA-Z0-9._+-]*|'') fail 'invalid package owner' ;;
    esac
    if [ ! -d "$licenses/$package" ]; then
        mkdir -- "$licenses/$package"
        pacman -Qlq -- "$package" > inventory
        copied=false
        while IFS= read -r entry; do
            case $entry in
                */) continue ;;
                "$prefix"/share/licenses/*) ;;
                *) continue ;;
            esac
            [ ! -L "$entry" ] || fail 'license is a link'
            [ -d "$entry" ] && continue
            [ -f "$entry" ] || fail 'invalid license'
            [ -s "$entry" ] || fail 'empty license'
            [ "$(realpath -e -- "$entry")" = "$entry" ] || fail 'noncanonical license path'
            relative=${entry#"$prefix/share/licenses/"}
            target="$licenses/$package/$relative"
            mkdir -p -- "${target%/*}"
            copy_verified "$entry" "$target"
            copied=true
        done < inventory
        [ "$copied" = true ] || fail "no license files for $package"
    fi
    printf '%s ' "$dll" >> "$licenses/PACKAGES"
    pacman -Q -- "$package" >> "$licenses/PACKAGES"
    copy_verified "$path" "$stage/$dll"
    for tools in "$stage/tools_x32" "$stage/tools_x64"; do
        [ -d "$tools" ] || continue
        [ ! -L "$tools" ] || fail 'invalid tool directory'
        copy_verified "$path" "$tools/$dll"
    done
done < runtime

# Independent PE import inspection catches dependencies omitted by a
# partial loader report. API sets are OS contracts, not on-disk files.
find "$stage" \( -iname '*.exe' -o -iname '*.dll' \) -print > binaries
while IFS= read -r image; do
    "$prefix/bin/objdump" -p "$image" > pe
    sed -n 's/\r$//;s/^[[:space:]]*DLL Name: //p' pe > imports
    [ -s imports ] || fail 'missing PE import table'
    while IFS= read -r name; do
        case $name in
            *[!A-Za-z0-9._+-]*) fail 'invalid PE import' ;;
            api-ms-win-*|ext-ms-win-*) continue ;;
        esac
        [ -f "${image%/*}/$name" ] || [ -f "$system/$name" ] || [ -f "$windows/SysWOW64/$name" ] ||
            fail "unresolved PE import $name"
    done < imports
done < binaries
resolve_images "$winpath" staged
cd "$stage"
find runtime-licenses -type f -print > "$tmp/files"
sort "$tmp/files" > "$tmp/sorted"
{
    sha256sum -- ./*.dll
    while IFS= read -r file; do sha256sum -- "$file"; done < "$tmp/sorted"
} > runtime-licenses/SHA256SUMS
sha256sum -c runtime-licenses/SHA256SUMS
