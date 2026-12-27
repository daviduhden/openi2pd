#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: isolated mixed Java/native I2PTunnel and proxy exchange.
#
# Usage: tunnel-proxy-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA] [PROBE]
#
# Starts one Java 2.14.1 router and one native router on private netid 42,
# seeds each other's signed RouterInfo, then runs the HTTP proxy, SOCKS
# proxy and client-tunnel matrix in both directions. All listeners,
# destinations and backend services stay on 127.0.0.1 with only .b32.i2p
# targets. Native address book persistence, reseed, outproxies, SAM, BOB,
# TUI and I2PControl are disabled; Java uses empty hosts/clients config
# without subscriptions or console. The script is for manual CI only and
# removes its temporary keys and state on exit.

set -eu

[ "$#" -ge 3 ] && [ "$#" -le 5 ] || {
	printf '%s\n' \
		'usage: tunnel-proxy-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA] [PROBE]' >&2
	exit 2
}
i2pd=$1
reference=$2
classpath=$3
java=${4:-java}
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
probe=${5:-"$script_dir/proxy-service-probe.pl"}

[ -x "$i2pd" ] || {
	printf 'native router is not executable: %s\n' "$i2pd" >&2
	exit 2
}
[ -f "$reference/installer/resources/hosts.txt" ] || {
	printf 'reference resources missing: %s/installer/resources\n' "$reference" >&2
	exit 2
}
[ -n "$classpath" ] || {
	printf '%s\n' 'Java classpath is empty' >&2
	exit 2
}
[ -r "$probe" ] || {
	printf 'probe is not readable: %s\n' "$probe" >&2
	exit 2
}
perl --version >/dev/null 2>&1 || {
	printf '%s\n' 'perl is required' >&2
	exit 2
}
command -v timeout >/dev/null 2>&1 || {
	printf '%s\n' 'timeout is required' >&2
	exit 2
}

umask 077
base=${RUNNER_TEMP:-${TMPDIR:-/tmp}}
work=$(mktemp -d "$base/openi2pd-tunnel-proxy.XXXXXXXX") || exit 1
chmod 700 "$work"
java_root=$work/java
native_root=$work/native
jbigi_dir=$work/jbigi
mkdir -p "$java_root" "$native_root" "$jbigi_dir"
mkdir -p "$java_root/state" "$java_root/control" "$java_root/keys"
mkdir -p "$native_root/keys"

if [ -f "$reference/installer/lib/jbigi/libjbigi-linux-none_64.so" ]; then
	ln -s "$reference/installer/lib/jbigi/libjbigi-linux-none_64.so" \
		"$jbigi_dir/libjbigi.so"
fi

java_ntcp=28611
java_udp=28612
java_i2cp=28655
native_ntcp=28601
native_udp=28602
native_i2cp=28654

java_http_backend=28701
java_tcp_backend=28702
java_http_dest=8080
java_tcp_dest=9090
java_http_proxy=28711
java_socks=28712
java_client=28713

native_http_backend=28801
native_tcp_backend=28802
native_http_dest=8080
native_tcp_dest=9090
native_http_proxy=28811
native_socks=28812
native_client=28813

java_http_token=openi2pd-java-http-ok
java_tcp_token=openi2pd-java-tcp-ok
native_http_token=openi2pd-native-http-ok
native_tcp_token=openi2pd-native-tcp-ok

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
	'reseed.disable = true' \
	'addressbook.enabled = false' \
	'persist.addressbook = false' >"$native_root/i2pd.conf"

printf '%s\n' \
	'[NATIVE-HTTP-SERVICE]' \
	'type = http' \
	'host = 127.0.0.1' \
	"port = $native_http_backend" \
	"inport = $native_http_dest" \
	'keys = keys/native-http.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'gzip = false' \
	'keepalive.i2p = false' \
	'' \
	'[NATIVE-TCP-SERVICE]' \
	'type = server' \
	'host = 127.0.0.1' \
	"port = $native_tcp_backend" \
	"inport = $native_tcp_dest" \
	'keys = keys/native-tcp.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'gzip = false' >"$native_root/prepare-tunnels.conf"

native_pid=
java_pid=
serve_http_pid=
serve_tcp_pid=

# shellcheck source=tests/interop/stop-process.sh
. "$script_dir/stop-process.sh"

on_exit() {
	oe_status=$?
	trap - EXIT INT TERM
	stop_process "$serve_http_pid" backend || true
	serve_http_pid=
	stop_process "$serve_tcp_pid" backend || true
	serve_tcp_pid=
	stop_process "$native_pid" native || true
	native_pid=
	stop_process "$java_pid" java || true
	java_pid=
	if [ "$oe_status" -ne 0 ]; then
		for oe_log in "$work"/native-*.log "$work"/seed-*.log "$work"/b32-*.log; do
			[ -f "$oe_log" ] || continue
			printf '%s\n' "--- $oe_log (head) ---" >&2
			head -n 80 "$oe_log" >&2 || true
			printf '%s\n' "--- $oe_log (tail) ---" >&2
			tail -n 120 "$oe_log" >&2 || true
		done
		for oe_log in "$work"/java-*.log; do
			[ -f "$oe_log" ] || continue
			printf '%s\n' "--- $oe_log (head) ---" >&2
			head -n 80 "$oe_log" >&2 || true
			printf '%s\n' "--- $oe_log (tail) ---" >&2
			tail -n 120 "$oe_log" >&2 || true
		done
		for oe_log in "$work"/serve-*.log; do
			[ -f "$oe_log" ] || continue
			printf '%s\n' "--- $oe_log (head) ---" >&2
			head -n 80 "$oe_log" >&2 || true
			tail -n 80 "$oe_log" >&2 || true
		done
		for oe_log in "$java_root"/logs/*.txt; do
			[ -f "$oe_log" ] || continue
			printf '%s\n' "--- $oe_log (head) ---" >&2
			head -n 80 "$oe_log" >&2 || true
			printf '%s\n' "--- $oe_log (tail) ---" >&2
			tail -n 80 "$oe_log" >&2 || true
		done
	fi
	rm -rf "$work"
	exit "$oe_status"
}
trap on_exit EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

start_native() {
	sn_label=$1
	shift
	"$i2pd" \
		--datadir="$native_root" --conf="$native_root/i2pd.conf" \
		--tunconf="$native_root/$sn_label-tunnels.conf" \
		--netid=42 \
		--host=127.0.0.1 --address4=127.0.0.1 \
		--port="$native_ntcp" --ntcp2.port="$native_ntcp" \
		--ssu2.port="$native_udp" \
		--httpproxy.enabled=0 --socksproxy.enabled=0 \
		--sam.enabled=0 --bob.enabled=0 --tui.enabled=0 \
		--i2pcontrol.enabled=0 \
		--i2cp.enabled=1 --i2cp.address=127.0.0.1 \
		--i2cp.port="$native_i2cp" \
		--loglevel=info "$@" >"$work/native-$sn_label.log" 2>&1 &
	native_pid=$!
}

start_java() {
	sj_label=$1
	shift
	rm -f "$java_root/ready"
	"$java" -Xmx512m -Djava.io.tmpdir="$work" \
		-Djava.library.path="$jbigi_dir" \
		-cp "$classpath" I2PTunnelExchange "$@" \
		>"$work/java-$sj_label.log" 2>&1 &
	java_pid=$!
}

prop_value() {
	pv_key=$1
	pv_file=$2
	[ -r "$pv_file" ] || return 0
	awk -F= -v key="$pv_key" \
		'$1 == key { print substr($0, index($0, "=") + 1); exit }' \
		"$pv_file"
}

wait_for_state() {
	ws_file=$1
	ws_expected=$2
	ws_pid=$3
	ws_limit=$4
	ws_i=0
	while [ "$ws_i" -lt "$ws_limit" ]; do
		if [ -r "$ws_file" ] &&
			[ "$(prop_value state "$ws_file")" = "$ws_expected" ]; then
			return 0
		fi
		kill -0 "$ws_pid" 2>/dev/null || return 1
		sleep 1
		ws_i=$((ws_i + 1))
	done
	return 1
}

# Prepare the native router and generate persistent native server keys.
start_native prepare
i=0
while { [ ! -s "$native_root/router.info" ] ||
	[ ! -s "$native_root/router.keys" ] ||
	[ ! -s "$native_root/keys/native-http.dat" ] ||
	[ ! -s "$native_root/keys/native-tcp.dat" ]; } &&
	[ "$i" -lt 90 ]; do
	kill -0 "$native_pid" 2>/dev/null || {
		printf '%s\n' 'native router exited during prepare' >&2
		exit 1
	}
	sleep 1
	i=$((i + 1))
done
[ -s "$native_root/router.info" ] &&
	[ -s "$native_root/router.keys" ] &&
	[ -s "$native_root/keys/native-http.dat" ] &&
	[ -s "$native_root/keys/native-tcp.dat" ] || {
	printf '%s\n' 'native prepare artifacts missing' >&2
	exit 1
}
sleep 2
stop_process "$native_pid" native || { native_pid=; exit 1; }
native_pid=

native_http_b32=$("$java" -cp "$classpath" I2PTunnelExchange b32 \
	"$native_root/keys/native-http.dat" 2>"$work/b32-native-http.log") || {
	cat "$work/b32-native-http.log" >&2 || true
	exit 1
}
native_tcp_b32=$("$java" -cp "$classpath" I2PTunnelExchange b32 \
	"$native_root/keys/native-tcp.dat" 2>"$work/b32-native-tcp.log") || {
	cat "$work/b32-native-tcp.log" >&2 || true
	exit 1
}
case "$native_http_b32" in
	*.b32.i2p) ;;
	*) printf '%s\n' 'invalid native HTTP destination' >&2; exit 1 ;;
esac
case "$native_tcp_b32" in
	*.b32.i2p) ;;
	*) printf '%s\n' 'invalid native TCP destination' >&2; exit 1 ;;
esac
[ "${#native_http_b32}" -eq 60 ] && [ "${#native_tcp_b32}" -eq 60 ] || {
	printf '%s\n' 'unexpected native destination length' >&2
	exit 1
}

# Prepare the Java router identity without peers.
start_java prepare prepare "$java_root" "$reference/installer/resources" \
	"$java_ntcp" "$java_udp" "$java_i2cp"
i=0
while [ ! -s "$java_root/ready" ] && [ "$i" -lt 120 ]; do
	kill -0 "$java_pid" 2>/dev/null || {
		printf '%s\n' 'Java router exited during prepare' >&2
		exit 1
	}
	sleep 1
	i=$((i + 1))
done
[ -s "$java_root/ready" ] || {
	printf '%s\n' 'Java prepare readiness marker missing' >&2
	exit 1
}
sleep 2
stop_process "$java_pid" java || { java_pid=; exit 1; }
java_pid=

"$java" -cp "$classpath" I2PTunnelExchange seed \
	"$java_root/router.info" "$native_root" >"$work/seed-java.log" 2>&1
"$java" -cp "$classpath" I2PTunnelExchange seed \
	"$native_root/router.info" "$java_root" >"$work/seed-native.log" 2>&1

# Start Java first, wait for its startup throttle window, then start native
# with restricted routing to the sole Java peer. Java readiness does not
# probe NTCP2 with connect/close, so loopback is not blocked.
start_java run run "$java_root" "$reference/installer/resources" \
	"$java_ntcp" "$java_udp" "$java_i2cp" \
	"$java_http_backend" "$java_tcp_backend" \
	"$java_http_dest" "$java_tcp_dest" \
	"$java_http_proxy" "$java_socks" "$java_client" \
	"$java_http_token" "$java_tcp_token"
i=0
while [ ! -s "$java_root/ready" ] && [ "$i" -lt 120 ]; do
	kill -0 "$java_pid" 2>/dev/null || {
		printf '%s\n' 'Java router exited during run startup' >&2
		exit 1
	}
	sleep 1
	i=$((i + 1))
done
[ -s "$java_root/ready" ] || {
	printf '%s\n' 'Java router readiness marker missing' >&2
	exit 1
}
java_started_at=$(date +%s)
java_hash=$(tr -d '\r\n' <"$java_root/ready")
[ -n "$java_hash" ] || {
	printf '%s\n' 'Java router readiness marker has no hash' >&2
	exit 1
}
wait_for_state "$java_root/state/java-services.properties" \
	destinations-ready "$java_pid" 120 || {
	printf '%s\n' 'Java destination marker missing' >&2
	exit 1
}
java_http_b32=$(prop_value java.http.b32 \
	"$java_root/state/java-services.properties")
java_tcp_b32=$(prop_value java.tcp.b32 \
	"$java_root/state/java-services.properties")
[ -n "$java_http_b32" ] && [ -n "$java_tcp_b32" ] || {
	printf '%s\n' 'Java service destinations missing' >&2
	exit 1
}

# Write the complete native tunnel configuration after Java destinations
# are known but before the native router starts.
printf '%s\n' \
	'[NATIVE-HTTP-SERVICE]' \
	'type = http' \
	'host = 127.0.0.1' \
	"port = $native_http_backend" \
	"inport = $native_http_dest" \
	'keys = keys/native-http.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'gzip = false' \
	'keepalive.i2p = false' \
	'' \
	'[NATIVE-TCP-SERVICE]' \
	'type = server' \
	'host = 127.0.0.1' \
	"port = $native_tcp_backend" \
	"inport = $native_tcp_dest" \
	'keys = keys/native-tcp.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'gzip = false' \
	'' \
	'[NATIVE-HTTP-PROXY]' \
	'type = httpproxy' \
	'address = 127.0.0.1' \
	"port = $native_http_proxy" \
	'keys = keys/native-http-proxy.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'addresshelper = false' \
	'' \
	'[NATIVE-SOCKS-PROXY]' \
	'type = socks' \
	'address = 127.0.0.1' \
	"port = $native_socks" \
	'keys = keys/native-socks.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'' \
	'[NATIVE-CLIENT-TUNNEL]' \
	'type = client' \
	'address = 127.0.0.1' \
	"port = $native_client" \
	"destination = $java_tcp_b32" \
	"destinationport = $java_tcp_dest" \
	'keys = keys/native-client.dat' \
	'signaturetype = 7' \
	'cryptotype = 4' \
	'i2cp.leaseSetType = 3' \
	'i2cp.leaseSetEncType = 4' \
	'inbound.length = 1' \
	'inbound.quantity = 1' \
	'inbound.lengthVariance = 0' \
	'outbound.length = 1' \
	'outbound.quantity = 1' \
	'outbound.lengthVariance = 0' \
	'i2p.streaming.profile = 2' \
	'connecttimeout = 60' >"$native_root/run-tunnels.conf"

elapsed=$(( $(date +%s) - java_started_at ))
if [ "$elapsed" -lt 100 ]; then
	printf '%s\n' 'Waiting for Java router startup tunnel throttle window...'
	sleep $((100 - elapsed))
fi

start_native run --trust.enabled=true --trust.routers="$java_hash"
i=0
while ! grep -Fq 'Daemon: Startup complete' "$work/native-run.log"; do
	if ! kill -0 "$native_pid" 2>/dev/null || [ "$i" -ge 60 ]; then
		printf '%s\n' 'Native startup marker missing before Java tunnel creation' >&2
		exit 1
	fi
	sleep 1
	i=$((i + 1))
done
kill -0 "$native_pid" 2>/dev/null || {
	printf '%s\n' 'native router exited during run startup' >&2
	exit 1
}
kill -0 "$java_pid" 2>/dev/null || {
	printf '%s\n' 'Java router exited during native startup' >&2
	exit 1
}

control_tmp=$java_root/control/native-targets.tmp
printf '%s\n' \
	"native.http.b32=$native_http_b32" \
	"native.tcp.b32=$native_tcp_b32" \
	"native.http.destinationPort=$native_http_dest" \
	"native.tcp.destinationPort=$native_tcp_dest" >"$control_tmp"
mv "$control_tmp" "$java_root/control/native-targets.properties"

wait_for_state "$java_root/state/java-tunnels.properties" ready \
	"$java_pid" 480 || {
	printf '%s\n' 'Java proxy and client tunnels did not become ready' >&2
	exit 1
}
kill -0 "$native_pid" 2>/dev/null || {
	printf '%s\n' 'native router exited before matrix probes' >&2
	exit 1
}

perl "$probe" serve-http "$native_http_backend" "$native_http_token" \
	>"$work/serve-http.log" 2>&1 &
serve_http_pid=$!
perl "$probe" serve-tcp "$native_tcp_backend" "$native_tcp_token" \
	>"$work/serve-tcp.log" 2>&1 &
serve_tcp_pid=$!
sleep 1
kill -0 "$serve_http_pid" 2>/dev/null || {
	printf '%s\n' 'native HTTP backend exited' >&2
	exit 1
}
kill -0 "$serve_tcp_pid" 2>/dev/null || {
	printf '%s\n' 'native TCP backend exited' >&2
	exit 1
}

run_probe() {
	rp_label=$1
	shift
	kill -0 "$java_pid" 2>/dev/null || {
		printf '%s\n' 'Java router exited during matrix' >&2
		exit 1
	}
	kill -0 "$native_pid" 2>/dev/null || {
		printf '%s\n' 'native router exited during matrix' >&2
		exit 1
	}
	printf 'MATRIX_CASE %s\n' "$rp_label"
	if ! timeout --kill-after=10s 200s perl "$probe" "$@"; then
		printf 'MATRIX_FAILED %s\n' "$rp_label" >&2
		exit 1
	fi
}

run_probe native-http-proxy-to-java-http http-proxy \
	127.0.0.1 "$native_http_proxy" \
	"$java_http_b32" "$java_http_dest" "$java_http_token" 150
run_probe native-socks-to-java-tcp socks \
	127.0.0.1 "$native_socks" \
	"$java_tcp_b32" "$java_tcp_dest" "$java_tcp_token" 150
run_probe native-client-to-java-tcp tcp-tunnel \
	127.0.0.1 "$native_client" "$java_tcp_token" 150

run_probe java-http-proxy-to-native-http http-proxy \
	127.0.0.1 "$java_http_proxy" \
	"$native_http_b32" "$native_http_dest" "$native_http_token" 150
run_probe java-socks-to-native-tcp socks \
	127.0.0.1 "$java_socks" \
	"$native_tcp_b32" "$native_tcp_dest" "$native_tcp_token" 150
run_probe java-client-to-native-tcp tcp-tunnel \
	127.0.0.1 "$java_client" "$native_tcp_token" 150

run_probe native-http-proxy-reject-loopback http-negative \
	127.0.0.1 "$native_http_proxy" \
	127.0.0.1 "$native_http_backend" 30 native
run_probe native-http-proxy-reject-private http-negative \
	127.0.0.1 "$native_http_proxy" 10.0.0.1 80 30 native
run_probe native-http-proxy-reject-clearnet http-negative \
	127.0.0.1 "$native_http_proxy" 192.0.2.1 80 30 native
run_probe native-socks-reject-loopback socks-negative \
	127.0.0.1 "$native_socks" 127.0.0.1 "$native_http_backend" 30 native
run_probe native-socks-reject-private socks-negative \
	127.0.0.1 "$native_socks" 10.0.0.1 80 30 native
run_probe native-socks-reject-clearnet socks-negative \
	127.0.0.1 "$native_socks" 192.0.2.1 80 30 native

run_probe java-http-proxy-reject-loopback http-negative \
	127.0.0.1 "$java_http_proxy" 127.0.0.1 "$java_http_backend" 30 java
run_probe java-http-proxy-reject-private http-negative \
	127.0.0.1 "$java_http_proxy" 10.0.0.1 80 30 java
run_probe java-http-proxy-reject-clearnet http-negative \
	127.0.0.1 "$java_http_proxy" 192.0.2.1 80 30 java
run_probe java-socks-reject-loopback socks-negative \
	127.0.0.1 "$java_socks" 127.0.0.1 "$java_http_backend" 30 java
run_probe java-socks-reject-private socks-negative \
	127.0.0.1 "$java_socks" 10.0.0.1 80 30 java
run_probe java-socks-reject-clearnet socks-negative \
	127.0.0.1 "$java_socks" 192.0.2.1 80 30 java

stop_process "$serve_http_pid" backend || { serve_http_pid=; exit 1; }
serve_http_pid=
stop_process "$serve_tcp_pid" backend || { serve_tcp_pid=; exit 1; }
serve_tcp_pid=
stop_process "$native_pid" native || { native_pid=; exit 1; }
native_pid=
stop_process "$java_pid" java || { java_pid=; exit 1; }
java_pid=
printf '%s\n' 'TUNNEL_PROXY_OK'
