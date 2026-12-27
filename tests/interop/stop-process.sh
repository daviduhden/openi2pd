# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: child shutdown for the Linux mixed-router drivers.
# Source from the parent shell so wait can observe the real child.
# Native handles TERM and returns normally. The JVM and Perl backend
# may exit with the Linux signal status after TERM.

stop_process() {
	sp_pid=$1
	sp_role=$2
	[ -n "$sp_pid" ] || return 0
	sp_sent=no
	sp_forced=no
	if kill -TERM "$sp_pid" 2>/dev/null; then
		sp_sent=yes
		sp_i=0
		while kill -0 "$sp_pid" 2>/dev/null && [ "$sp_i" -lt 200 ]; do
			sleep 0.1
			sp_i=$((sp_i + 1))
		done
		if kill -0 "$sp_pid" 2>/dev/null; then
			sp_forced=yes
			kill -KILL "$sp_pid" 2>/dev/null || true
		fi
	fi
	sp_status=0
	wait "$sp_pid" 2>/dev/null || sp_status=$?
	if [ "$sp_sent" = yes ] && [ "$sp_forced" = no ]; then
		case "$sp_role:$sp_status" in
		native:0 | java:0 | java:143 | backend:0 | backend:143) return 0 ;;
		esac
	fi
	printf 'Unexpected %s shutdown (TERM=%s forced=%s exit=%s)\n' \
		"$sp_role" "$sp_sent" "$sp_forced" "$sp_status" >&2
	return 1
}
