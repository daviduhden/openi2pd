#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: entrypoint.
#
# Container entrypoint that links the image-baked certificate tree into
# the persisted data directory, prepends image default arguments and
# execs the router. --help runs the router's own help without touching
# the data directory or starting the router.
#
# DATA_DIR and DEFAULT_ARGS are required ENV values supplied by the
# image and may be overridden by the operator. DATA_DIR must be writable
# by the runtime user so the certificate link can be created; the baked
# certificate directory itself is read-only reference data.
#

COMMAND=/usr/local/bin/i2pd
# The runtime user needs write access to DATA_DIR; see the header for
# the ENV contract. Keep files created in the persisted volume private.
umask 077
# The daemon runs in the foreground and only chdirs when it self-daemonizes,
# so enter the data directory before exec for relative configuration paths.
# Only the first argument selects the help fast path.

if [ "$1" = "--help" ]; then
	set -- "$COMMAND" --help
else
	cd "$DATA_DIR" || exit 1
	# The data directory is a persisted volume; do not fail or duplicate
	# link when the container is restarted with the same volume.
	[ -e "$DATA_DIR/certificates" ] || [ -L "$DATA_DIR/certificates" ] ||
		ln -s /i2pd_certificates "$DATA_DIR/certificates"
	# No errexit is set: a failed link attempt does not itself stop
	# startup. DEFAULT_ARGS is a shell word list; field splitting and
	# pathname expansion apply to its unquoted contents. Explicit
	# arguments remain separate in "$@".
	# shellcheck disable=SC2086
	set -- "$COMMAND" $DEFAULT_ARGS "$@"
fi

# Replace the entrypoint shell so the router receives container stop
# signals directly. No shell remains to relay them or reap the child.
exec "$@"
