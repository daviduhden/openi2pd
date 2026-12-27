#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: verify Linux child status handling without a router.
set -eu
script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
# shellcheck source=tests/interop/stop-process.sh
. "$script_dir/stop-process.sh"

# A default TERM exit is expected from the Java launcher. A native
# daemon must instead catch the signal and return normally.
sleep 30 &
stop_process "$!" java
sleep 30 &
if stop_process "$!" native; then
	printf '%s\n' 'native signal exit was accepted' >&2
	exit 1
fi
