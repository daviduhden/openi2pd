#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: isolated mixed Java/native router exchange.
#
# Usage: mixed-router-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA]
#
# Starts one Java 2.14.1 router and one native router on private netid
# 42, seeds each other's signed RouterInfo, then exchanges real I2CP
# application payloads in both directions through the two routers.
# Compare SAM greetings and binary streams before stopping the same pair.
# Everything runs on loopback; reseed, proxies, BOB, TUI and
# I2PControl are disabled. The script is for manual CI only.
set -eu

[ "$#" -ge 3 ] && [ "$#" -le 4 ] || {
	printf '%s\n' 'usage: mixed-router-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA]' >&2
	exit 2
}
i2pd=$1
reference=$2
classpath=$3
java=${4:-java}
script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)

[ -x "$i2pd" ] || {
	printf 'native router is not executable: %s\n' "$i2pd" >&2
	exit 2
}
[ -f "$reference/installer/resources/hosts.txt" ] || {
	printf 'reference resources missing: %s/installer/resources\n' "$reference" >&2
	exit 2
}
[ -n "$classpath" ] || {
	printf 'Java classpath is empty\n' >&2
	exit 2
}

# Fail before starting either router if the launcher's namespace or
# privilege drop is missing. The live client repeats this check.
perl "$script_dir/clients/sam-stream-exchange.pl" --check-isolation
ulimit -c 0

base=${RUNNER_TEMP:-${TMPDIR:-/tmp}}
work=$(mktemp -d "$base/openi2pd-mixed.XXXXXXXX") || exit 1
umask 077
java_root=$work/java
native_root=$work/native
client_root=$work/client
jbigi_dir=$work/jbigi
mkdir -p "$java_root" "$native_root" "$client_root" "$jbigi_dir"
# The reference build omits jbigi.jar. Without native jbigi,
# SystemVersion.isSlow() is true and Java publishes the moderate-congestion
# 'D' capability, which native rejects for client tunnels. Load the
# reference's prebuilt x86_64 library so the Java router advertises normal
# capabilities.
if [ -f "$reference/installer/lib/jbigi/libjbigi-linux-none_64.so" ]; then
	ln -s "$reference/installer/lib/jbigi/libjbigi-linux-none_64.so" "$jbigi_dir/libjbigi.so"
fi
# The router starts these pools even with the HTTP and SOCKS proxies off.
# Match the single available peer and the tunnel/proxy fixture.
printf '%s\n' \
	'ipv4 = true' \
	'ipv6 = false' \
	'nat = false' \
	'nettime.enabled = false' \
	'upnp.enabled = false' \
	'reservedrange = false' \
	'tunneldiversity = false' \
	'exploratory.inbound.length = 1' \
	'exploratory.outbound.length = 1' \
	'exploratory.inbound.quantity = 1' \
	'exploratory.outbound.quantity = 1' \
	'shareddest.inbound.length = 1' \
	'shareddest.outbound.length = 1' \
	'shareddest.inbound.quantity = 1' \
	'shareddest.outbound.quantity = 1' \
	'floodfill = true' \
	'addressbook.enabled = false' \
	'persist.addressbook = false' \
	'reseed.disable = true' >"$native_root/i2pd.conf"
native_pid=
java_pid=
phase=preparation

# shellcheck source=tests/interop/stop-process.sh
. "$script_dir/stop-process.sh"

on_exit() {
	status=$?
	trap - EXIT INT TERM
	stop_process "$native_pid" native || true
	stop_process "$java_pid" java || true
	# Startup and transport logs may include session material even
	# before the stream probes. Emit only controlled stage names.
	if [ "$status" -ne 0 ]; then
		printf 'Mixed exchange stopped during %s (status %s)\n' "$phase" "$status" >&2
	fi
	rm -rf "$work"
	exit "$status"
}
trap on_exit EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

start_native() {
	label=$1
	shift
	"$i2pd" \
		--datadir="$native_root" --conf="$native_root/i2pd.conf" \
		--netid=42 \
		--host=127.0.0.1 --address4=127.0.0.1 \
		--port=28601 --ntcp2.port=28601 --ssu2.port=28602 \
		--httpproxy.enabled=0 --socksproxy.enabled=0 \
		--sam.enabled=1 --sam.address=127.0.0.1 --sam.port=28656 --sam.portudp=28658 \
		--bob.enabled=0 --tui.enabled=0 --i2pcontrol.enabled=0 \
		--i2cp.enabled=1 --i2cp.address=127.0.0.1 --i2cp.port=28654 \
		--loglevel=info "$@" >"$work/native-$label.log" 2>&1 &
	native_pid=$!
}

start_java_server() {
	label=$1
	rm -f "$java_root/ready" "$java_root/router.ping"
	"$java" -Xmx512m -Djava.io.tmpdir="$work" -Djava.library.path="$jbigi_dir" \
		-cp "$classpath" MixedRouterExchange server "$java_root" "$reference/installer/resources" \
		28611 28612 28655 >"$work/java-$label.log" 2>&1 &
	java_pid=$!
	i=0
	while [ ! -s "$java_root/ready" ] && [ "$i" -lt 120 ]; do
		kill -0 "$java_pid" 2>/dev/null || return 1
		sleep 1
		i=$((i + 1))
	done
	[ -s "$java_root/ready" ]
}

# Prepare both router identities without peers.
start_native prepare
i=0
while { [ ! -s "$native_root/router.info" ] || [ ! -s "$native_root/router.keys" ]; } && [ "$i" -lt 90 ]; do
	kill -0 "$native_pid" 2>/dev/null || {
		printf '%s\n' 'native router exited during prepare' >&2
		exit 1
	}
	sleep 1
	i=$((i + 1))
done
[ -s "$native_root/router.info" ] && [ -s "$native_root/router.keys" ] || {
	printf '%s\n' 'native router.info/keys not created' >&2
	exit 1
}
sleep 2
stop_process "$native_pid" native || {
	native_pid=; exit 1
}
native_pid=
start_java_server prepare
sleep 2
stop_process "$java_pid" java || {
	java_pid=; exit 1
}
java_pid=

phase=seeding
"$java" -cp "$classpath" MixedRouterExchange seed "$java_root/router.info" "$native_root" \
	>"$work/seed-java.log" 2>&1
"$java" -cp "$classpath" MixedRouterExchange seed "$native_root/router.info" "$java_root" \
	>"$work/seed-native.log" 2>&1

# Restart both routers with each other's signed RouterInfo in netDb. Java
# RouterThrottleImpl clamps rejectStartupTime to a 90 s minimum and declines
# inbound tunnel builds until then. Native creates one-hop router bootstrap
# tunnels (inbound/outbound) as soon as it learns a peer, plus the client
# one-hop pool, so start native only after Java's startup window has elapsed;
# otherwise the only peer is marked declined for 5.5 minutes. Java readiness
# no longer probes NTCP2 with connect/close, so loopback is not blocked.
phase=bootstrap
java_started_at=$(date +%s)
start_java_server run
# The Java writer publishes a single canonical Base64 Hash and a final LF.
# Require the exact record before passing the value to the trust option.
[ "$(wc -c <"$java_root/ready")" -eq 45 ] &&
	LC_ALL=C grep -Exq '[A-Za-z0-9~-]{42}[AEIMQUYcgkosw048]=' "$java_root/ready" &&
	cmp -s "$native_root/seeded-peer" "$java_root/ready" &&
	IFS= read -r java_hash <"$java_root/ready" || {
	printf '%s\n' 'Java router readiness marker is invalid' >&2
	exit 1
}
elapsed=$(($(date +%s) - java_started_at))
if [ "$elapsed" -lt 100 ]; then
	printf '%s\n' 'Waiting for Java router startup tunnel throttle window...'
	sleep $((100 - elapsed))
fi
# Restricted routing to the sole Java peer makes native's DetectExternalIP
# mark IPv4 reachable because no external peer test is possible in a
# two-router loopback network. Without the published 'R' capability Java's
# allowAsIBGW rejects native for Java client inbound tunnels.
start_native run --trust.enabled=true --trust.routers="$java_hash"
kill -0 "$native_pid" 2>/dev/null || {
	printf '%s\n' 'native router exited during run startup' >&2
	exit 1
}
kill -0 "$java_pid" 2>/dev/null || {
	printf '%s\n' 'Java router exited during run startup' >&2
	exit 1
}
phase=I2CP
timeout --kill-after=10s 480s "$java" -Xmx512m -Djava.io.tmpdir="$work" \
	-Djava.library.path="$jbigi_dir" -cp "$classpath" MixedRouterExchange client \
	"$reference/installer/resources" "$client_root" 28655 28654 >"$work/client.log" 2>&1
# A zero exit alone cannot demonstrate that both payload checks ran.
# Print only the fixed completion marker on the success path.
grep -aFx 'MIXED_EXCHANGE_OK native->java->native I2CP payloads verified' "$work/client.log" || {
	printf '%s\n' 'I2CP payload completion marker missing' >&2
	exit 1
}
phase=SAM-HELLO
if [ -n "${SAM_EVIDENCE:-}" ]; then
	case "${INTEROP_MAJOR:-}" in
	3 | 4) ;;
	*)
		printf '%s\n' 'Expected an OpenSSL 3 or 4 mixed-router build' >&2
		exit 2
		;;
	esac
	mkdir -m 700 "$SAM_EVIDENCE"
	sam_start=$(date +%s)
	sam_status=0
	perl "$script_dir/sam-version-probe.pl" 28657 28656 >"$SAM_EVIDENCE/sam.tsv" || sam_status=$?
	sam_end=$(date +%s)
	printf '%s\n' "$sam_status" >"$SAM_EVIDENCE/sam.status"
	cat "$SAM_EVIDENCE/sam.tsv"
	report_status=0
	perl "$script_dir/reports/sam-report.pl" "$SAM_EVIDENCE/sam.tsv" "$SAM_EVIDENCE/report" \
		"$sam_status" "${NATIVE_SHA:?}" "${JAVA_SHA:?}" Linux "$(uname -m)" clang++ "OpenSSL-${INTEROP_MAJOR:?}" \
		"$((sam_end - sam_start))" || report_status=$?
	[ "$sam_status" -eq 0 ] || exit "$sam_status"
	[ "$report_status" -eq 0 ] || exit "$report_status"
else
	perl "$script_dir/sam-version-probe.pl" 28657 28656
fi

# Preserve the stream result separately from the eight HELLO cases. The
# evidence directory belongs to this provider and this pair of revisions.
stream_dir=${SAM_EVIDENCE:-$work}
phase=SAM-STREAM
stream_status=0
stream_start=$(date +%s)
timeout --kill-after=10s 490s perl "$script_dir/clients/sam-stream-exchange.pl" \
	--isolated-netid-42 28657 28656 >"$stream_dir/sam-stream.tsv" || stream_status=$?
stream_end=$(date +%s)
printf '%s\n' "$stream_status" >"$stream_dir/sam-stream.status"
report_status=0
if [ -n "${SAM_EVIDENCE:-}" ]; then
	# sam-report.pl has already checked the SHA arguments for this pair.
	# Provider identifies the native build selected by the workflow.
	{
		printf 'native_sha\tjava_sha\tprovider\tduration_seconds\tstatus\n'
		printf '%s\t%s\tOpenSSL-%s\t%s\t%s\n' "$NATIVE_SHA" "$JAVA_SHA" \
			"$INTEROP_MAJOR" "$((stream_end - stream_start))" "$stream_status"
	} >"$stream_dir/sam-stream-meta.tsv"
	perl "$script_dir/reports/sam-report.pl" --stream "$stream_dir/sam-stream.tsv" \
		"$stream_dir/stream-report" "$stream_status" "$NATIVE_SHA" "$JAVA_SHA" \
		Linux "$(uname -m)" clang++ "OpenSSL-$INTEROP_MAJOR" "$((stream_end - stream_start))" || report_status=$?
fi
# A failed probe takes precedence over the reporter's incomplete-evidence
# exit code. Retain the report for the supervisor in either case.
[ "$stream_status" -eq 0 ] || exit "$stream_status"
[ "$report_status" -eq 0 ] || exit "$report_status"
cat "$stream_dir/sam-stream.tsv"
phase=shutdown
stop_process "$native_pid" native || {
	native_pid=; exit 1
}
native_pid=
stop_process "$java_pid" java || {
	java_pid=; exit 1
}
java_pid=
phase=identities
"$java" -cp "$classpath" MixedRouterExchange verify "$java_root" "$native_root" \
	>"$work/verify.log" 2>&1
printf '%s\n' 'MIXED_NETWORK_OK'
