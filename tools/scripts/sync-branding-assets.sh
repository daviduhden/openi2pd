#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: mirror assets/branding into docs/assets/branding.
#
# This script copies every regular file (including future terminal and
# guidelines assets), preserves permissions, replaces stale mirror files
# and fails closed on symlinks, special files or unsafe paths. It never
# modifies assets/branding.

set -eu

usage() {
    echo "usage: $0 [repository-root]" >&2
    exit 2
}

if [ "$#" -gt 1 ]; then
    usage
fi

script_dir=$(CDPATH= cd "$(dirname "$0")" && pwd)
if [ "$#" -eq 1 ]; then
    root=$(CDPATH= cd "$1" && pwd)
else
    root=$(CDPATH= cd "$script_dir/../.." && pwd)
fi

src="$root/assets/branding"
dst="$root/docs/assets/branding"

fail() {
    echo "sync-branding-assets: $*" >&2
    exit 1
}

[ -d "$root" ] || fail "root is not a directory: $root"
[ -d "$src" ] || fail "missing source tree: $src"
[ -d "$root/docs" ] || fail "missing documentation tree: $root/docs"

# Refuse symlinks in the source path chain or at the mirror destination.
for path in "$root/assets" "$src" "$root/docs" "$root/docs/assets" "$dst"; do
    if [ -L "$path" ]; then
        fail "refusing symlink path: $path"
    fi
done

# Reject symlinks, sockets, FIFOs, devices and other non-regular entries.
unsafe=$(find "$src" \( -type l -o \( ! -type f ! -type d \) \) -print) ||
    fail "could not inspect source tree: $src"
if [ -n "$unsafe" ]; then
    fail "unsafe non-regular or symlink entry under $src"
fi

# Reject filenames containing a newline; they cannot be mirrored safely.
newline_hit=$(find "$src" -exec sh -c '
    case "$1" in
        *"
"*) printf x ;;
    esac
' sh {} \;) || fail "could not inspect source filenames under $src"
if [ -n "$newline_hit" ]; then
    fail "unsafe newline in a path under $src"
fi

# Only ever replace the canonical mirror directory.
case "$dst" in
    "$root/docs/assets/branding") ;;
    *) fail "unexpected mirror destination: $dst" ;;
esac

rm -rf "$dst"
mkdir -p "$dst"
cp -Rp "$src/." "$dst/"

count=$(find "$dst" -type f -print | wc -l | tr -d '[:space:]')
echo "synced $count branding file(s) to $dst"
