#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: isolated mixed Java/native I2PTunnel and proxy exchange.
#
# Usage: tunnel-proxy-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA]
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

[ "$#" -ge 3 ] && [ "$#" -le 4 ] || {
	printf '%s\n' \
		'usage: tunnel-proxy-exchange.sh I2PD REFERENCE_ROOT JAVACP [JAVA]' >&2
	exit 2
}
i2pd=$1
reference=$2
classpath=$3
java=${4:-java}
script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
probe=$script_dir/proxy-service-probe.pl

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
command -v timeout >/dev/null 2>&1 || {
	printf '%s\n' 'timeout is required' >&2
	exit 2
}
ulimit -c 0

# These names enter the generated tunnel configuration. Require canonical
# 256-bit Base32 with one significant bit in the last character.
valid_b32() {
	[ "${#1}" -eq 60 ] &&
		printf '%s\n' "$1" | LC_ALL=C grep -Eq '^[a-z2-7]{51}[aq]\.b32\.i2p$'
}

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
	# Router and backend logs can contain destinations or peer-controlled
	# text. Keep them private even when the exchange fails.
	if [ "$oe_status" -ne 0 ]; then
		printf 'TUNNEL_PROXY_FAILED client=%s stage=%s exit=%s\n' \
			"$client_side" "$stage" "$oe_status" >&2
	fi
	rm -rf "$work"
	exit "$oe_status"
}

# Use fresh identities and transit budgets for each direction.
run_direction() (
	client_side=$1
	# Verify each fresh pair before creating keys or starting either router.
	perl "$script_dir/clients/sam-stream-exchange.pl" --check-isolation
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
		'cryptotype = 0' \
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
		'cryptotype = 0' \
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
	stage=prepare-native

	# shellcheck source=tests/interop/stop-process.sh
	. "$script_dir/stop-process.sh"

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
			--i2pcontrol.enabled=0 --i2cp.enabled=0 \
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
	stop_process "$native_pid" native || {
		native_pid=; exit 1
	}
	native_pid=

	stage=native-destinations
	native_http_b32=$("$java" -cp "$classpath" I2PTunnelExchange b32 \
		"$native_root/keys/native-http.dat" 2>"$work/b32-native-http.log")
	native_tcp_b32=$("$java" -cp "$classpath" I2PTunnelExchange b32 \
		"$native_root/keys/native-tcp.dat" 2>"$work/b32-native-tcp.log")
	valid_b32 "$native_http_b32" && valid_b32 "$native_tcp_b32" &&
		[ "$native_http_b32" != "$native_tcp_b32" ] || {
		printf '%s\n' 'invalid or repeated native destination' >&2
		exit 1
	}

	# Prepare the Java router identity without peers.
	stage=prepare-java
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
	stop_process "$java_pid" java || {
		java_pid=; exit 1
	}
	java_pid=

	stage=seed
	"$java" -cp "$classpath" I2PTunnelExchange seed \
		"$java_root/router.info" "$native_root" >"$work/seed-java.log" 2>&1
	"$java" -cp "$classpath" I2PTunnelExchange seed \
		"$native_root/router.info" "$java_root" >"$work/seed-native.log" 2>&1

	# Start Java first, wait for its startup throttle window, then start native
	# with restricted routing to the sole Java peer. Java readiness does not
	# probe NTCP2 with connect/close, so loopback is not blocked.
	stage=java-startup
	java_started_at=$(date +%s)
	start_java run run "$java_root" "$reference/installer/resources" \
		"$java_ntcp" "$java_udp" "$java_i2cp" \
		"$java_http_backend" "$java_tcp_backend" \
		"$java_http_dest" "$java_tcp_dest" \
		"$java_http_proxy" "$java_socks" "$java_client" \
		"$java_http_token" "$java_tcp_token" "$client_side"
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
	# Consume exactly one canonical Base64 Hash and a final LF before
	# passing the value to the native trust option.
	[ "$(wc -c <"$java_root/ready")" -eq 45 ] &&
		LC_ALL=C grep -Exq '[A-Za-z0-9~-]{42}[AEIMQUYcgkosw048]=' "$java_root/ready" &&
		cmp -s "$native_root/seeded-peer" "$java_root/ready" &&
		IFS= read -r java_hash <"$java_root/ready" || {
		printf '%s\n' 'Java router readiness marker has an invalid hash' >&2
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
	valid_b32 "$java_http_b32" && valid_b32 "$java_tcp_b32" &&
		[ "$java_http_b32" != "$java_tcp_b32" ] &&
		[ "$java_http_b32" != "$native_http_b32" ] &&
		[ "$java_http_b32" != "$native_tcp_b32" ] &&
		[ "$java_tcp_b32" != "$native_http_b32" ] &&
		[ "$java_tcp_b32" != "$native_tcp_b32" ] || {
		printf '%s\n' 'invalid or repeated Java service destination' >&2
		exit 1
	}

	# Reuse the server definitions that generated the native keys.
	if [ "$client_side" = java ]; then
		cp "$native_root/prepare-tunnels.conf" "$native_root/run-tunnels.conf"
	else
		printf '%s\n' \
			'[NATIVE-HTTP-PROXY]' \
			'type = httpproxy' \
			'address = 127.0.0.1' \
			"port = $native_http_proxy" \
			'keys = keys/native-http-proxy.dat' \
			'signaturetype = 7' \
			'cryptotype = 0' \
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
			'cryptotype = 0' \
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
			'cryptotype = 0' \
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
	fi

	elapsed=$(($(date +%s) - java_started_at))
	if [ "$elapsed" -lt 100 ]; then
		printf '%s\n' 'Waiting for Java router startup tunnel throttle window...'
		sleep $((100 - elapsed))
	fi

	stage=native-startup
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

	stage=java-tunnels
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
	marker=$java_root/state/java-tunnels.properties
	[ "$(prop_value clientSide "$marker")" = "$client_side" ] &&
		[ "$(prop_value java.http.b32 "$marker")" = "$java_http_b32" ] &&
		[ "$(prop_value java.tcp.b32 "$marker")" = "$java_tcp_b32" ] &&
		[ "$(prop_value native.http.b32 "$marker")" = "$native_http_b32" ] &&
		[ "$(prop_value native.tcp.b32 "$marker")" = "$native_tcp_b32" ] &&
		[ "$(prop_value java.http.destinationPort "$marker")" = "$java_http_dest" ] &&
		[ "$(prop_value java.tcp.destinationPort "$marker")" = "$java_tcp_dest" ] &&
		[ "$(prop_value native.http.destinationPort "$marker")" = "$native_http_dest" ] &&
		[ "$(prop_value native.tcp.destinationPort "$marker")" = "$native_tcp_dest" ] &&
		[ "$(prop_value java.http.backendPort "$marker")" = "$java_http_backend" ] &&
		[ "$(prop_value java.tcp.backendPort "$marker")" = "$java_tcp_backend" ] &&
		[ "$(prop_value java.httpProxy.port "$marker")" = "$java_http_proxy" ] &&
		[ "$(prop_value java.socks.port "$marker")" = "$java_socks" ] &&
		[ "$(prop_value java.client.port "$marker")" = "$java_client" ] || {
		printf '%s\n' 'Java tunnel marker does not match this router pair' >&2
		exit 1
	}
	kill -0 "$native_pid" 2>/dev/null || {
		printf '%s\n' 'native router exited before matrix probes' >&2
		exit 1
	}

	wait_for_backend() {
		wb_i=0
		while [ "$wb_i" -lt 10 ]; do
			kill -0 "$1" 2>/dev/null || return 1
			if printf 'PROXY_PROBE_SERVER %s\n' "$2" | cmp -s - "$work/$2.log"; then
				return 0
			fi
			sleep 1
			wb_i=$((wb_i + 1))
		done
		return 1
	}

	# Only the server side runs backends. The negative probes reserve
	# the client side's HTTP port to detect any direct connection.
	if [ "$client_side" = java ]; then
		stage=native-backends
		perl "$probe" serve-http "$native_http_backend" "$native_http_token" \
			>"$work/serve-http.log" 2>&1 &
		serve_http_pid=$!
		perl "$probe" serve-tcp "$native_tcp_backend" "$native_tcp_token" \
			>"$work/serve-tcp.log" 2>&1 &
		serve_tcp_pid=$!
		wait_for_backend "$serve_http_pid" serve-http &&
			wait_for_backend "$serve_tcp_pid" serve-tcp || {
			printf '%s\n' 'native backend readiness failed' >&2
			exit 1
		}
		server_side=native
		http_proxy=$java_http_proxy
		socks=$java_socks
		client=$java_client
		guard_port=$java_http_backend
		http_b32=$native_http_b32
		http_dest=$native_http_dest
		http_token=$native_http_token
		tcp_b32=$native_tcp_b32
		tcp_dest=$native_tcp_dest
		tcp_token=$native_tcp_token
	else
		server_side=java
		http_proxy=$native_http_proxy
		socks=$native_socks
		client=$native_client
		guard_port=$native_http_backend
		http_b32=$java_http_b32
		http_dest=$java_http_dest
		http_token=$java_http_token
		tcp_b32=$java_tcp_b32
		tcp_dest=$java_tcp_dest
		tcp_token=$java_tcp_token
	fi

	# Derive labels from actual requests. Require nine distinct results
	# and check each verdict independently of the probe's exit status.
	completed=0
	run_probe() {
		rp_expected=$1
		case "$1" in
		http-proxy) rp_label=$client_side-http-proxy-to-$server_side-http ;;
		socks) rp_label=$client_side-socks-to-$server_side-tcp ;;
		tcp-tunnel) rp_label=$client_side-client-to-$server_side-tcp ;;
		http-negative | socks-negative)
			[ "$7" = "$client_side" ] || exit 1
			case "$4" in
			127.0.0.1) rp_kind=loopback ;;
			10.0.0.1) rp_kind=private ;;
			192.0.2.1) rp_kind=clearnet ;;
			*) exit 1 ;;
			esac
			if [ "$1" = http-negative ]; then
				rp_label=$client_side-http-proxy-reject-$rp_kind
				case "$client_side:$rp_kind" in
				native:clearnet) rp_expected='http-negative status=502' ;;
				java:clearnet) rp_expected='http-negative status=503' ;;
				*) rp_expected='http-negative status=403' ;;
				esac
			else
				rp_label=$client_side-socks-reject-$rp_kind
				case "$client_side:$rp_kind" in
				java:*) rp_expected='socks-negative reply=2,4' ;;
				native:clearnet) rp_expected='socks-negative reply=8' ;;
				*) rp_expected='socks-negative reply=2' ;;
				esac
			fi ;;
		*) exit 1 ;;
		esac
		stage=$rp_label
		rp_output=$work/$rp_label.result
		[ ! -e "$rp_output" ] || exit 1
		kill -0 "$java_pid" 2>/dev/null || {
			printf '%s\n' 'Java router exited during matrix' >&2
			exit 1
		}
		kill -0 "$native_pid" 2>/dev/null || {
			printf '%s\n' 'native router exited during matrix' >&2
			exit 1
		}
		printf 'MATRIX_CASE %s\n' "$rp_label"
		if ! timeout --kill-after=10s 200s perl "$probe" "$@" >"$rp_output" ||
			! printf 'PROXY_PROBE_OK %s\n' "$rp_expected" | cmp -s - "$rp_output"; then
			printf 'MATRIX_FAILED %s\n' "$rp_label" >&2
			exit 1
		fi
		printf 'PROXY_PROBE_OK %s\n' "$rp_expected"
		completed=$((completed + 1))
	}

	run_probe http-proxy 127.0.0.1 "$http_proxy" "$http_b32" "$http_dest" "$http_token" 150
	run_probe socks 127.0.0.1 "$socks" "$tcp_b32" "$tcp_dest" "$tcp_token" 150
	run_probe tcp-tunnel 127.0.0.1 "$client" "$tcp_token" 150
	run_probe http-negative 127.0.0.1 "$http_proxy" 127.0.0.1 "$guard_port" 30 "$client_side"
	run_probe http-negative 127.0.0.1 "$http_proxy" 10.0.0.1 80 30 "$client_side"
	run_probe http-negative 127.0.0.1 "$http_proxy" 192.0.2.1 80 30 "$client_side"
	run_probe socks-negative 127.0.0.1 "$socks" 127.0.0.1 "$guard_port" 30 "$client_side"
	run_probe socks-negative 127.0.0.1 "$socks" 10.0.0.1 80 30 "$client_side"
	run_probe socks-negative 127.0.0.1 "$socks" 192.0.2.1 80 30 "$client_side"

	[ "$completed" -eq 9 ] || exit 1
	stage=shutdown
	stop_process "$serve_http_pid" backend || {
		serve_http_pid=; exit 1
	}
	serve_http_pid=
	stop_process "$serve_tcp_pid" backend || {
		serve_tcp_pid=; exit 1
	}
	serve_tcp_pid=
	stop_process "$native_pid" native || {
		native_pid=; exit 1
	}
	native_pid=
	stop_process "$java_pid" java || {
		java_pid=; exit 1
	}
	java_pid=
	stage=identities
	"$java" -cp "$classpath" I2PTunnelExchange verify "$java_root" "$native_root" \
		>"$work/verify.log" 2>&1
)

run_direction native
run_direction java
printf '%s\n' 'TUNNEL_PROXY_OK'
