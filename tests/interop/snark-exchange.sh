#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# One ordered pair of BitTorrent clients per manually selected Linux job.
# Keep router bootstrap separate from peer admission and byte verification.
set -eu

[ "$#" -eq 4 ] || exit 2
i2pd=$1
reference=$2
classpath=$3
java=$4
script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
client=$script_dir/clients/snark-exchange.pl
for snark_path in "$i2pd" "$reference" "$classpath" "${RUNNER_TEMP:-}"; do
	case "$snark_path" in
	/*) ;;
	*) exit 2 ;;
	esac
done
case "${SNARK_ROLES:-}" in
JN | NJ | JJ | NN) ;;
*) exit 2 ;;
esac
case "${INTEROP_MAJOR:-}" in
3 | 4) ;;
*) exit 2 ;;
esac
[ "${JAVA_SHA:-}" = a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7 ] || exit 2
[ -n "${NATIVE_SHA:-}" ] && [ "${#NATIVE_SHA}" -eq 40 ] &&
	printf '%s\n' "$NATIVE_SHA" | LC_ALL=C grep -Exq '[0-9a-f]{40}' || exit 2
[ -x "$i2pd" ] && [ -f "$reference/installer/resources/hosts.txt" ] && [ -n "$classpath" ] || exit 2
perl "$client" --check-isolation
# shellcheck source=tests/interop/stop-process.sh
. "$script_dir/stop-process.sh"

ulimit -c 0
umask 077
work=$(mktemp -d "${RUNNER_TEMP:?}/openi2pd-snark.XXXXXXXX")
native_root=$work/native
java_root=$work/java
lab=$work/lab
native_pid=
java_pid=
snark_pid=
client_pid=
phase=preparation

on_exit() {
	status=$?
	# Finish reaping every child before removing its private files,
	# including when the job receives a second cancellation signal.
	trap - EXIT
	trap '' HUP INT TERM
	stop_process "$client_pid" backend || true
	stop_process "$snark_pid" java || true
	stop_process "$native_pid" native || true
	stop_process "$java_pid" java || true
	if [ "$status" -ne 0 ]; then
		printf 'Snark %s stopped during %s (status %s)\n' "$SNARK_ROLES" "$phase" "$status" >&2
		if [ -f "$lab/failure" ]; then
			failure_text=$(head -c 1000 "$lab/failure")
			printf 'Snark failure location: %s\n' "$failure_text" >&2
		fi
	fi
	cd /
	rm -rf "$work"
	exit "$status"
}
trap on_exit EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

mkdir "$native_root" "$java_root" "$lab" "$lab/seed" "$lab/sink" "$work/jbigi" "$work/home"
# Keep relative logs, crash reports and runtime scratch files disposable.
HOME=$work/home
TMPDIR=$work
export HOME TMPDIR
cd "$work"
# Keep Java's congestion classification compatible with the sole remote hop.
ln -s "$reference/installer/lib/jbigi/libjbigi-linux-none_64.so" "$work/jbigi/libjbigi.so"
[ -f "$work/jbigi/libjbigi.so" ] || exit 1
# The router pair carries both directions of every one-hop tunnel.
printf '%s\n' \
	'i2np.bandwidth.inboundKBytesPerSecond=2048' 'i2np.bandwidth.outboundKBytesPerSecond=2048' \
	'i2np.bandwidth.inboundBurstKBytesPerSecond=2048' 'i2np.bandwidth.outboundBurstKBytesPerSecond=2048' \
	>"$java_root/router.config"
printf '%s\n' \
	'ipv4 = true' 'ipv6 = false' 'nat = false' 'bandwidth = P' \
	'nettime.enabled = false' 'upnp.enabled = false' \
	'reservedrange = false' 'tunneldiversity = false' \
	'exploratory.inbound.length = 1' 'exploratory.outbound.length = 1' \
	'exploratory.inbound.quantity = 1' 'exploratory.outbound.quantity = 1' \
	'shareddest.inbound.length = 1' 'shareddest.outbound.length = 1' \
	'shareddest.inbound.quantity = 1' 'shareddest.outbound.quantity = 1' \
	'floodfill = true' 'reseed.disable = true' \
	'addressbook.enabled = false' 'persist.addressbook = false' >"$native_root/i2pd.conf"

add_tunnel() {
	printf '%s\n' \
		"[$1]" 'type = torrents' "torrentsdir = $lab/$1" \
		'keys = transient' 'signaturetype = 7' \
		'i2cp.leaseSetType = 3' 'i2cp.leaseSetEncType = 4' \
		'inbound.length = 1' 'outbound.length = 1' \
		'inbound.lengthVariance = 0' 'outbound.lengthVariance = 0' \
		'inbound.quantity = 1' 'outbound.quantity = 1' \
		'dht = false' 'opentrackers = false' '' >>"$native_root/tunnels.conf"
}

start_native() {
	tui_enabled=$1
	shift
	"$i2pd" --datadir="$native_root" --conf="$native_root/i2pd.conf" \
		--tunconf="$native_root/tunnels.conf" --netid=42 \
		--host=127.0.0.1 --address4=127.0.0.1 \
		--port=28601 --ntcp2.port=28601 --ssu2.port=28602 \
		--httpproxy.enabled=0 --socksproxy.enabled=0 \
		--sam.enabled=0 --bob.enabled=0 --i2pcontrol.enabled=0 --i2cp.enabled=0 \
		--tui.enabled="$tui_enabled" --loglevel=error "$@" >/dev/null 2>&1 &
	native_pid=$!
}

start_java() {
	rm -f "$java_root/ready" "$java_root/router.ping"
	"$java" -Xmx512m -Djava.io.tmpdir="$work" -Djava.library.path="$work/jbigi" \
		-cp "$classpath" MixedRouterExchange server "$java_root" "$reference/installer/resources" \
		28611 28612 28655 >/dev/null 2>&1 &
	java_pid=$!
	i=0
	while [ ! -s "$java_root/ready" ] && [ "$i" -lt 125 ]; do
		kill -0 "$java_pid" 2>/dev/null || return 1
		sleep 1
		i=$((i + 1))
	done
	[ -s "$java_root/ready" ]
}

# Never create application tunnels while the routers are still unpaired.
: >"$native_root/tunnels.conf"
start_native 0
i=0
while [ ! -s "$native_root/router.info" ] || [ ! -s "$native_root/router.keys" ]; do
	[ "$i" -lt 90 ] && kill -0 "$native_pid" 2>/dev/null || exit 1
	sleep 1
	i=$((i + 1))
done
sleep 2
stop_process "$native_pid" native || { native_pid=; exit 1; }
native_pid=
start_java
stop_process "$java_pid" java || { java_pid=; exit 1; }
java_pid=
phase=seeding
"$java" -cp "$classpath" MixedRouterExchange seed "$java_root/router.info" "$native_root" >/dev/null 2>&1
"$java" -cp "$classpath" MixedRouterExchange seed "$native_root/router.info" "$java_root" >/dev/null 2>&1

phase=bootstrap
start_java
[ "$(wc -c <"$java_root/ready")" -eq 45 ] &&
	LC_ALL=C grep -Exq '[A-Za-z0-9~-]{42}[AEIMQUYcgkosw048]=' "$java_root/ready" &&
	cmp -s "$native_root/seeded-peer" "$java_root/ready" &&
	IFS= read -r java_hash <"$java_root/ready" || exit 1
# RouterThrottleImpl rejects early tunnel builds for at least 90 seconds.
sleep 100
case "$SNARK_ROLES" in N?) add_tunnel seed ;; esac
case "$SNARK_ROLES" in ?N) add_tunnel sink ;; esac
start_native 1 --trust.enabled=true --trust.routers="$java_hash"
kill -0 "$native_pid" 2>/dev/null && kill -0 "$java_pid" 2>/dev/null || exit 1
phase=swarm
"$java" -Xmx512m -Djava.io.tmpdir="$work" -Djava.library.path="$work/jbigi" \
	-cp "$classpath" SnarkExchange --isolated-netid-42 "$lab" "$SNARK_ROLES" >/dev/null 2>&1 &
snark_pid=$!
perl "$client" --isolated-netid-42 "$work" "$SNARK_ROLES" "$native_pid" "$snark_pid" &
client_pid=$!
wait "$client_pid" || { client_pid=; exit 1; }
client_pid=
phase=shutdown
wait "$snark_pid" || { snark_pid=; exit 1; }
snark_pid=
[ -f "$lab/complete" ] || exit 1
cmp -s "$lab/verified" "$lab/complete" || exit 1
stop_process "$native_pid" native || { native_pid=; exit 1; }
native_pid=
stop_process "$java_pid" java || { java_pid=; exit 1; }
java_pid=
phase=identities
"$java" -cp "$classpath" MixedRouterExchange verify "$java_root" "$native_root" >/dev/null 2>&1
printf 'SNARK_NETWORK_OK %s native=%s java=%s OpenSSL-%s\n' \
	"$SNARK_ROLES" "$NATIVE_SHA" "$JAVA_SHA" "$INTEROP_MAJOR"
