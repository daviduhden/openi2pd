<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents regression and interoperability checks.

-->

# Java interoperability test harness

This directory is a reproducible, **static-first** differential test harness for
the I2P wire protocols. It pins the official I2P Java router as a reference,
checks in only fixtures whose bytes can be derived unambiguously from the
specification and the pinned source, and defines how a C++ harness is compared
against them.

Java is **not** a build or runtime dependency of openi2pd. Nothing here is
compiled into the router or downloaded at runtime. The checked-in fixture
validator is registered as the static CTest test `interop-static`, and
`snark-interop-static` checks the isolated Snark driver and scenario contract;
the pure-parser binary `interop-vector-peer` is registered as `interop-vectors`
and, with a separate historical fixture checkout, `interop-reference-vectors`.
The pinned Java checkout and the mixed-router exchange remain opt-in because
they require an external, read-only reference tree. Use an isolated
network with synthetic identities and content for peer tests. Record
fixture results separately from live transfers in each direction.

## Current target and historical fixture provenance

| Item | Value |
|---|---|
| Repository | `https://github.com/i2p/i2p.i2p` (official mirror) |
| Current target tag | `i2p-2.14.1` |
| Target commit | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Annotated tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |
| Target checked | 2026-12-21, external tag object and peeled commit inspected. Java execution remains pending. |
| Existing corpus tag | `i2p-2.13.0` |
| Corpus commit | `9134f808337b401e8e53c73734c81fab04280c9d` |

Keep the clone outside this repository and make it read-only:

```sh
git clone --depth 1 --branch i2p-2.14.1 \
  https://github.com/i2p/i2p.i2p.git /var/tmp/i2p-java-2.14.1
chmod -R a-w /var/tmp/i2p-java-2.14.1
I2P_JAVA_REFERENCE=/var/tmp/i2p-java-2.14.1 \
  tests/interop/check-reference.sh
```

`check-reference.sh` checks the exact annotated tag and peeled commit,
requires a clean checkout and warns when the directory is writable.
Git replacement objects and optional index refreshes are disabled.

The checked-in JSON/hex fixtures and their Java line citations retain their
original 2.13.0 provenance. `check-vectors.pl --reference` checks that older
source, with `I2P_JAVA_FIXTURE_REFERENCE` as its default environment variable.
The checker reads cited Java lines from blobs at the pinned corpus commit.
Checkout filters and alternate working-tree contents cannot supply the lines.
It deliberately does not inherit `I2P_JAVA_REFERENCE`, which names the current
2.14.1 target. Updating the target neither re-derives fixtures nor establishes
2.14.1 compatibility. Keep the historical checkout separate:

```sh
git clone --depth 1 --branch i2p-2.13.0 \
  https://github.com/i2p/i2p.i2p.git /var/tmp/i2p-java-2.13.0
chmod -R a-w /var/tmp/i2p-java-2.13.0
```

CMake uses `I2PD_INTEROP_REFERENCE` for the 2.14.1 target and
`I2PD_INTEROP_FIXTURE_REFERENCE` for the historical 2.13.0 corpus. Either
optional checkout may be supplied independently.

## Layout

| Path | Purpose |
|---|---|
| `FIXTURES.md` | Complete fixture matrix for every protocol area, with provenance and capture status. |
| `check-reference.sh` | POSIX `sh` tag/commit/clean/read-only check. |
| `check-vectors.pl` | Static fixture validator and optional differential runner. |
| `vectors/valid/` | Checked-in well-formed inputs and expected parses. |
| `vectors/malformed/` | Checked-in invalid inputs that Java rejects. |
| `vectors/README.md` | Case schema and C++ harness contract. |
| `templates/` | Deterministic rules that contain no wire keys/signatures; documentation for future test targets, not parsed by `check-vectors.pl`. |
| `I2PTunnelExchange.java` | Isolated Java 2.14.1 router and real I2PTunnel server/proxy/client harness for the proxy matrix. |
| `tunnel-proxy-exchange.sh` | POSIX `sh` orchestrator for the bidirectional mixed Java/native I2PTunnel proxy matrix. |
| `proxy-service-probe.pl` | Bounded loopback-only HTTP/SOCKS/TCP probe and local backend fixture. |

## Quick start (static only)

```sh
# Validate the reference tag, commit, cleanliness and read-only state.
I2P_JAVA_REFERENCE=/var/tmp/i2p-java-2.14.1 \
  tests/interop/check-reference.sh

# Validate every checked-in fixture: SHA-256, I2NP size/checksum and I2CP
# length framing. Java provenance citations are skipped when the reference is
# not supplied.
perl tests/interop/check-vectors.pl

# With the historical corpus reference, also check tag/commit/cleanliness and Java
# file/line/substring provenance.
I2P_JAVA_FIXTURE_REFERENCE=/var/tmp/i2p-java-2.13.0 \
  perl tests/interop/check-vectors.pl --require-reference

# List cases without reading inputs.
tests/interop/check-vectors.pl --list

# Check one case.
tests/interop/check-vectors.pl --case i2np-dblookup-ratchet-pubkey
```

The static validator prints `STATIC-OK` per case and ends with:

```text
differential cases not executed: no --binary supplied
```

This is the only validation performed in this repository. It does not prove
that the C++ parser agrees with Java.

## Differential mode

The user supplies a C++ test binary; the script never builds or downloads it:

```sh
tests/interop/check-vectors.pl \
  --reference /var/tmp/i2p-java-2.13.0 \
  --binary /path/to/interop-vector-peer
```

Contract: the binary is invoked once per case as

```sh
interop-vector-peer --case CASE_ID /absolute/path/to/decoded-input
```

`decoded-input` is a private temporary file containing the fixture bytes after
`format` decoding (`hex` comments and whitespace are stripped, then the hex is
decoded; `raw` bytes are copied unchanged). It must exit 0 and print one JSON
object to stdout. It must not touch the network, the system clock, or the Java
tree. The runner compares JSON semantically and reports `PASS`, `FAIL`,
`KNOWN-GAP` or `UNEXPECTED-PASS`.

The pure-parser harness is `tests/interop/vector-peer.cpp`, built as
`interop-vector-peer` and registered in CTest as both `interop-vectors` and
`interop-reference-vectors` (the latter when the historical fixture checkout is
configured). The manual Linux interop job builds it and requires the exact
verdict set through `tests/interop/check-ctest-verdicts.pl`. The
`i2np-dblookup-ratchet-pubkey` case remains a documented known gap until the
proposal-154 derived-key KDF is implemented.

The static fixtures run in CTest as `interop-static`, and
`snark-interop-static` runs the source-only Snark contract. The manual Linux
`interop` CI job includes both `interop-static` and `snark-interop-static` in
its exact CTest selection and verdict list; the validation `skills-static`
job invokes `tests/check-snark-interop.cmake` directly. The `interop` CI job
clones the current 2.14.1 target and historical 2.13.0 corpus source into
separate temporary read-only directories, runs `check-reference.sh` for the
target and checks corpus provenance against 2.13.0.

## Private router pair and SAM streams

The manual Linux workflow's `java_mixed_interop` input enables the mixed
and tunnel jobs. Both use a new Linux network namespace named `interop`
with only `lo`, no external route and a host-scoped `198.51.100.1/32`
address for Java NetMonitor. All fixture listeners use `127.0.0.1`.
Before any router starts, the launcher drops supplementary groups and all
capability sets, sets no-new-privileges and restores the runner's nonzero
UID and GID. The Java and Perl helpers check the namespace, interface and
process privileges. Both routers disable time synchronization, UPnP and
reseeding. Exploratory and application tunnels use the single available hop.

Each router first prepares its identity in a fresh directory. The shared
`InteropIsolation.java` helper checks each signed RouterInfo, including
the 4 KiB bound, exact end of input, network ID 42, loopback addresses and
distinct identities. It installs the verified bytes in the peer's netDb.
The native trust option takes the restarted Java router's hash only after
it matches the seed. After shutdown the helper compares both final signed
identities with the seeds before either job can report completion.

Compile `MixedRouterExchange.java` and `InteropIsolation.java` together
with the reference router, core, SAM and streaming jars. The
[mixed driver](mixed-router-exchange.sh) starts an independent Java
client JVM. It connects over TCP to Java on 28655 and native on 28654.
Both I2CP clients send distinct application bytes with protocol 17. Java to
native uses ports 1234 to 2345 and native to Java uses 2345 to 1234. Each
receiver checks the protocol, both ports and the complete payload. One
360-second deadline covers session setup, retries, delivery and closure.
Java's embedded SAM bridge can use the internal I2CP queue. Its TCP options
use `I2PClient.PROP_TCP_HOST` and `I2PClient.PROP_TCP_PORT` for the same
Java listener.

Java SAM listens on TCP 28657 and native SAM on TCP 28656 with UDP 28658.
The HELLO probe compares eight independent version expectations on both
listeners. The [SAM 3.2 stream client](clients/sam-stream-exchange.pl) then
creates four transient sessions, checks each public destination with
`NAMING LOOKUP NAME=ME` and keeps the control connections open.

| Connector | Acceptor | FROM_PORT | TO_PORT |
|---|---|---|---|
| Java 1 | Native 1 | 31001 | 41001 |
| Native 1 | Java 1 | 31002 | 41002 |
| Java 2 | Java 1 | 31003 | 41003 |
| Native 2 | Native 1 | 31004 | 41004 |

Within one 480-second deadline, each stream must return the expected peer
and port header, deliver 66,059 bytes in **each direction** and end with
exact EOF on both sockets. The first 11 binary bytes accompany CONNECT
and ACCEPT. The remaining 66,048 bytes comprise 256 numbered blocks with
all byte values. Keep the two [SAM reports](reports/README.md) separate.
Only a completed exchange, clean shutdown and identity checks can yield
`MIXED_NETWORK_OK`. Current source changes await authorized manual CI.

## Isolated I2PSnark file exchange

The manual Linux input `snark_interop` selects `snark-interop` independently
of the SAM and proxy jobs. It defaults to false. Each authorized job uses
a new private network and router pair as above. The first letter names the
seed and the second the receiver. Run JN, NJ, JJ and NN separately with
OpenSSL 3.x and 4.x. J runs the Java 2.14.1 I2PSnark engine. N runs a
native `type=torrents` tunnel. JJ and NN are controls using the same router
topology and tracker. A result for one pair says nothing about another.

The job builds core, router, Streaming and SAM in a disposable copy of the
pinned tree. A JDK with Java 17 APIs compiles [SnarkExchange.java](SnarkExchange.java)
against those jars and the reference `apps/i2psnark/java/src` source path.
Only the CI counterpart needs these classes. The native daemon needs
torrents and TUI IPC enabled. The [launcher](snark-exchange.sh) takes the
native binary, read-only Java root, fixture classpath and Java executable.
The workflow supplies `NATIVE_SHA`, `JAVA_SHA`, `SNARK_ROLES`, `INTEROP_MAJOR`
and `RUNNER_TEMP` in the unprivileged Linux x86-64 namespace. Keep the
1,800-second outer timeout and the private temporary tree. No listener
uses the host network. The common Java router helper also starts its
loopback SAM listener, which this driver leaves unused.

The [Perl controller](clients/snark-exchange.pl) checks isolation before
router startup and verifies the native Unix socket's mode, UID and peer
PID. Only the seed receives the generated counter stream. The tracker
accepts I2P Streaming requests on a third transient destination. It checks
the announce host, authenticated sender, topic, event and initial bytes
left. Its only referral is the seed's 32-byte destination hash, returned
to a distinct receiver. DHT, open trackers, web seeds and public reseeding
are excluded. Java uses `SnarkManager` with explicit additions and its
normal 2.14.1 LeaseSet encryption selection. Native and tracker LeaseSets
use type 4. Each native application tunnel has a separate transient identity.
The lab sets both router rates to 2,048 KB/s and both Java application
rates to 512 KB/s. The harness clears the pinned Java bandwidth-rate
estimator between fixtures and after each baseline while leaving both
configured caps unchanged, preventing an over-limit burst estimate from
delaying automatic unchoking after the receiver is replaced. If Java byte
progress stalls for ten seconds, the measurement resends outstanding
requests and retries the pinned peer request path so a transient 2.14.1
pipeline-zero rate response does not leave a connected peer idle until
the streaming timeout. If a stalled Java transfer has no connected peers
after tracker discovery, the measurement re-adds the destination hash
already recorded by the tracker through the pinned coordinator path; the
receiver drives recovery, or the seed when the receiver is native, because
the 15-minute tracker announce floor would otherwise leave the fixture
silent. Reconnects are throttled to ten seconds and clear the Java rate
estimator.

Each pair runs the three [file fixtures](FIXTURES.md#12-isolated-i2psnark-file-exchange)
in order. TEST-4706 covers only the M fixture with the hex BTIH magnet;
Base32 (TEST-4724), legacy `maggot://` topics (TEST-4725) and the S magnet
(TEST-4726) are explicit open rows not exercised by this driver. The
application budget is 1,400 seconds. Session setup gets at
most 300 seconds. Each fixture allows 200 for seeding, 180 for discovery,
180 for magnet metadata when applicable, 420 for payload and 180 for the
final recheck. The shared-piece repair allows another 60 seconds to stop
the receiver, 180 for rediscovery and 180 for repair, all within the
application budget. Java applies a local 390-second deadline to ordinary
payload and magnet-metadata traffic measurements, and a local 180-second
deadline to repair measurements. A local measurement timeout records
bounded peer, choke/interest, completion, bitfield and piece counts. A
timeout, malformed reply, uncertain administrative outcome,
unexpected child exit or different final identity fails the job.

The tracker waits for receiver EOF after the stop response before
signaling `bundle.stopped`. Before the damaged payload is published, the
stationary seeder must also observe the old peer gone: the Java seed
drains its peer list before `bundle.paused`, and the Perl driver waits for
a native seed's `detail.peers` to reach zero after `bundle.stopped`. In
the Java-receiver lanes (JJ and NJ), the stopped receiver is removed from
its `SnarkManager`, and a fresh `Snark` is re-added from the saved
`.torrent` after `bundle.damaged`; the replacement, its full storage
recheck and its first repair announce share the 180-second rediscovery
stage. The fresh receiver has a new
BitTorrent peer ID on the same manager destination, preserving the
tracker identity binding, and fresh coordinator, tracker and storage
state. Its full storage check and stable recheck must find exactly the
damaged shared piece missing before it starts; the download counter is
offset by the stopped receiver's baseline so the repaired traffic record
still asserts the aggregate total plus one piece. The old stopped
receiver is removed before the replacement is admitted, and the final
stop and recheck close only the replacement receiver and the seed before
a pair passes the file check. Failures retain bounded redacted
diagnostics without printing paths, destination records or keys. The
shell has 100 seconds after the outer timeout to stop four children and
remove private files.

`SNARK_TRANSFER` records synthetic paths, sizes, topic, info length, piece
checks, traffic, repair bytes, SHA-256 and elapsed milliseconds. Wait for
`SNARK_NETWORK_OK` after the Java client exits successfully, both routers
stop and both final signed identities match their seeds. Only the fixed
`snark-result.json` outcome report is uploaded. Keep work directories,
raw diagnostics, destination records and torrent files out of artifacts.
The `snark-interop-static` CTest checks source wiring and scenario
consistency; `validation.yml` `skills-static` runs the same checker directly,
and the Linux `interop` job selects `snark-interop-static` alongside
`interop-static`. These are static source checks only. The live trials and
the [remaining scenario assertions](scenarios/README.md) await approval.

## Signed destination exchange

The Linux interop job enables `I2PD_INTEROP_IDENTITY`. An ephemeral
native producer emits only two signed public frames to a pipe. Java
reads 391 bytes for Ed25519 and 395 for P-521, checks a sentinel,
reserializes each stream and verifies the signature. A changed padding
byte or a signed extent covering the sentinel must fail verification.
The separate array overload attempts to copy 256 bytes from a typed
32-byte public key at Destination.java line 123 in Java 2.14.1.
Only that exact array exception is classified as a producer divergence.
A returned array must match in full. Keep the stream assertions mandatory
and the native truncation and expired offline tests independent.

## Isolated I2PTunnel and proxy exchange

`tests/interop/tunnel-proxy-exchange.sh`, `I2PTunnelExchange.java` and
`proxy-service-probe.pl` prepare a separate bidirectional I2PTunnel/proxy
matrix. The manual `tunnel-proxy-interop` job in `.github/workflows/build-linux.yml`
runs it once per OpenSSL major. Current source changes await manual CI on
the exact candidate revision.

### Java build prerequisites

The authorized workflow builds the pinned Java 2.14.1 reference outside
the checkout. This lane needs the streaming and I2PTunnel jars and the
`gnu-getopt.jar` runtime jar when the reference build produces it.

```sh
reference="$RUNNER_TEMP/i2p-java"
build="$RUNNER_TEMP/i2p-java-build"
classes="$RUNNER_TEMP/tunnel-proxy-classes"
rm -rf "$build" "$classes"
cp -a "$reference" "$build"
chmod -R u+w "$build"
(cd "$build" && ant -q buildCore buildrouter buildStreaming buildI2PTunnelJars)
classpath="$classes:$build/build/i2p.jar:$build/build/router.jar"
classpath="$classpath:$build/build/mstreaming.jar:$build/build/streaming.jar"
classpath="$classpath:$build/build/i2ptunnel.jar"
for library in "$build/build/gnu-getopt.jar" "$build/core/java/build/gnu-getopt.jar"; do
  if [ -f "$library" ]; then
    classpath="$classpath:$library"
    break
  fi
done
mkdir -p "$classes"
javac -proc:none -encoding UTF-8 -cp "$classpath" \
  -d "$classes" tests/interop/I2PTunnelExchange.java tests/interop/InteropIsolation.java
```

The build host needs the JDK, `ant`, `gettext`, `perl`, `git` and
`ca-certificates` already used by the manual Linux workflow. The reference
checkout remains read-only. The tunnel helper implements `prepare`, `run` and
`b32` and shares `seed` and `verify` with the mixed driver.

### Authorized CI invocation

The workflow runs this command inside the private namespace after dropping
privileges. Running it outside that context fails the mandatory preflight.

```sh
timeout --kill-after=30s 2400s tests/interop/tunnel-proxy-exchange.sh \
  "$PWD/build-tunnel-proxy/i2pd" "$reference" "$classpath" java
```

The driver uses the sibling `proxy-service-probe.pl` and an `i2pd` built with default proxy, client and
server-tunnel support (the opt-in CI job builds `build-tunnel-proxy/i2pd`).
The script owns the fixed loopback port set
28601-28602, 28611-28612, 28655, 28701-28702, 28711-28713, 28801-28802
and 28811-28813. Those ports must be free. All temporary router trees, keys,
configurations, markers and backend PID state live under
`${RUNNER_TEMP:-${TMPDIR:-/tmp}}/openi2pd-tunnel-proxy.*` with mode `0700` and
are removed by the `EXIT`/`INT`/`TERM` trap. No private key is written into the
repository, passed as a command-line argument or printed. Synthetic key files
use mode `0600` (Java exclusive creation or the native private atomic writer)
for Ed25519 signing. LeaseSet2 encryption is explicitly restricted to ECIES
X25519 (`option.i2cp.leaseSetEncType=4` on Java and `i2cp.leaseSetEncType=4`
on native) so no ML-KEM parameter set is negotiated; native identities also use
the Java-compatible 256-byte ElGamal identity field (`cryptotype=0`).

### Matrix

Both routers run on private network ID 42 with only `127.0.0.1` listeners and
seeded mutual RouterInfo files. Native address book persistence/subscriptions are disabled,
while Java uses empty `hosts.txt`/`clients.config` with no subscriptions or
console loaded; outproxies, SAM, BOB, TUI and I2PControl are disabled. All
application targets are `.b32.i2p`; no public DNS, TLS outproxy or clearnet
connection is used. The Java router stays on its startup throttle window
before the native router starts, matching `mixed-router-exchange.sh`.

| Case | Path | Verified payload |
|---|---|---|
| `native-http-proxy-to-java-http` | local probe -> native HTTP proxy -> Java `I2PTunnelHTTPServer` -> Java loopback HTTP backend | exact HTTP body `openi2pd-java-http-ok\n` |
| `native-socks-to-java-tcp` | local probe -> native SOCKS proxy -> Java `I2PTunnelServer` -> Java loopback TCP backend | exact TCP line `PONG openi2pd-java-tcp-ok\n` |
| `native-client-to-java-tcp` | local probe -> native `I2PTunnelClient` -> Java `I2PTunnelServer` -> Java loopback TCP backend | exact TCP line `PONG openi2pd-java-tcp-ok\n` |
| `java-http-proxy-to-native-http` | local probe -> Java `I2PTunnelHTTPClient` -> native `I2PTunnelHTTPServer` -> native loopback HTTP backend | exact HTTP body `openi2pd-native-http-ok\n` |
| `java-socks-to-native-tcp` | local probe -> Java `I2PSOCKSTunnel` -> native `I2PTunnelServer` -> native loopback TCP backend | exact TCP line `PONG openi2pd-native-tcp-ok\n` |
| `java-client-to-native-tcp` | local probe -> Java `I2PTunnelClient` -> native `I2PTunnelServer` -> native loopback TCP backend | exact TCP line `PONG openi2pd-native-tcp-ok\n` |

The Java service maps only destination ports 8080 and 9090 to the HTTP
and TCP backends. Its default target is the unused port 1. Native server
tunnels select the same destination ports through `inport`. Both supervisors
check the assigned destinations and ports before admitting a probe.

Each side also runs six negative controls. The probe connects only to the
local proxy, sends an IPv4 literal and checks the full refusal through EOF.
The client's unused HTTP backend port must receive no connection.

| Target | Native HTTP | Java HTTP | Native SOCKS5 REP | Java SOCKS5 REP |
|---|---|---|---|---|
| `127.0.0.1` | 403 | 403 | 2 | 2 then 4 |
| `10.0.0.1` | 403 | 403 | 2 | 2 then 4 |
| `192.0.2.1` | 503 | 503 | 8 | 2 then 4 |

Java 2.14.1 writes a second SOCKS5 refusal while handling the exception
from the first. Both Java frames carry `0.0.0.0` and port zero as a domain
address. Native sends one domain address echoing the target and port.
The probe requires the exact sequence for the selected client side.

A historical matrix result in
[the validation matrix](../../.agents/audits/ci/VALIDATION-MATRIX.md) predates the
tightened probe: that earlier run checked refusal codes, while the current
`proxy-service-probe.pl` requires the exact per-side HTTP status or complete
SOCKS5 refusal byte sequence, reads through EOF, rejects extra bytes and checks
that the unused local HTTP backend receives no connection. The historical
result does not validate this tightened probe or the current source tree; no
current-tree probe run is claimed.

The probe caps HTTP headers and bodies separately at 64 KiB and uses
150-second positive and 30-second negative deadlines. Positive probes
can retry while tunnels are starting. Malformed HTTP 200 responses,
truncated SOCKS5 successes, wrong bodies, extra bytes and missing EOF
after a payload fail the case. Output contains fixed `MATRIX_CASE` and
`PROXY_PROBE_OK` labels with allowlisted numeric status or reply codes.
Failures identify the client, stage and exit status. Router and backend
logs stay in the disposable tree, which is deleted on exit. Both directions
and all 18 cases must finish before `TUNNEL_PROXY_OK`.

The probe also provides `serve-http` and `serve-tcp` loopback backend modes for
the native service tunnels. The Java helper runs equivalent bounded loopback
HTTP/TCP backends internally so the Java-published services are real server
tunnels from the Java reference tree, not synthetic peers.

### Limits and coordination notes

- This lane exercises the Java 2.14.1 `I2PTunnel` and proxy implementations on one
  isolated loopback host; it is not a public-network, TLS, UDP, IRC, torrent or
  device test and does not contact Java peers outside the seeded pair.
- Java 2.14.1 rejects a destination key certificate whose encryption type is
  not `ELGAMAL_2048` in `CreateSessionMessage` (`proposal 145` unsupported), so
  the persistent Java key files use the standard Ed25519 destination
  certificate while `option.i2cp.leaseSetEncType=4` restricts LeaseSet2
  encryption to ECIES X25519. Java `startHttpClient()` does not pass a
  private key file to `runHttpClient()`, so the Java HTTP proxy destination is
  transient Ed25519 with the same X25519-only LeaseSet2 option; the helper
  leaves `persistentClientKey` unset for that tunnel. Java server tunnels,
  Java SOCKS, Java client tunnel and all native tunnels/proxies use persistent
  synthetic key files in the disposable tree; native key files use Ed25519
  signing with the same ElGamal identity field. Java 2.14.1 Streaming
  copies 256 bytes in `Destination.writeBytes` during SYN verification
  and fails for a 32-byte X25519 identity key. This restriction is
  independent of the LeaseSet2 encryption key.
- Each direction uses a fresh pair of routers. The Java helper publishes
  destination addresses and waits for native startup before launching
  controllers. The first pair runs native clients against Java servers.
  The second pair runs Java clients against native servers. Separate
  transit budgets keep unused tunnels from competing with the probes.
  Both directions must complete before the script reports success.
- Integration prepared: `.github/workflows/build-linux.yml` has the opt-in
  `tunnel-proxy-interop` job (`java_mixed_interop`, OpenSSL 3.x/4.x) that
  builds Java `buildI2PTunnelJars`, compiles `I2PTunnelExchange.java` and runs
  `tunnel-proxy-exchange.sh`; `tools/tests/perl-portability.t` and
  `tools/CMakeLists.txt` include `proxy-service-probe.pl`; and
  `tests/check-build-system.cmake` and
  `tools/scripts/check-workflows.pl` pin the harness, isolation, gate and
  inventory. Each positive/negative invocation is exactly the `run_probe`
  line in `tunnel-proxy-exchange.sh`; the script returns zero only after all
  eighteen probes print `PROXY_PROBE_OK` and `TUNNEL_PROXY_OK`. Integration is
  static only; no workflow or probe was executed.

## Java 2.14.1 ECDSA SU3 exchange

The manual Linux `interop` job enables `I2PD_INTEROP_SU3`. It compiles
`Su3Exchange.java` against the pinned checkout's `core/java/src` with
the same JDK 17+ used for the Noise exchange. The native `su3-peer`
target links the production reseed reader. Both are test-only targets.

| CTest | Java SigType | Wire ID | Signature length |
|---|---|---|---|
| `interop-su3-P256` | `ECDSA_SHA256_P256` | 1 | 64 |
| `interop-su3-P384` | `ECDSA_SHA384_P384` | 2 | 96 |
| `interop-su3-P521` | `ECDSA_SHA512_P521` | 3 | 132 |

Each JVM creates a disposable 0700 profile. Java's `KeyPairGenerator`
creates a pair for the selected curve and a second pair for another curve
under the same test subject. The native peer's `--certificate` mode reads
one ephemeral PKCS#8 key from an anonymous pipe under a ten-second deadline.
Only the public X.509 certificate goes to disk. A truncated DER control
must produce no certificate. OpenSSL checks the self-signature and Java
independently checks the subject, issuer, validity, key and signature.
The pinned Java `SU3File.write` signs a ZIP carrying one synthetic member.
`SU3File.verifyAndMigrate` must reproduce the ZIP and reject independent
content and signature mutations without retaining the rejected output.
The sources are under `core/java/src/net/i2p/crypto` in the current
comparison checkout. The historical vector checkout is never used here.

The native reader loads one test anchor, authenticates the same file via
`ImportLocal` and passes its signed bytes to `Reseeder::ExtractSigned`.
The observer checks the exact extracted marker and withholds it from netDb.
Both native verification paths must reject the two altered files. The
import path also rejects truncation, appended bytes and a newly loaded
certificate on the wrong curve before entering the extractor. These
tests exercise the in-process verifier and the signed container format.
They do not exercise IPC, real RouterInfo admission or live reseed servers.

Each case has a 120-second deadline. Missing curve support fails the
case. The job disables core dumps and removes its private temporary tree
on exit. Each provider job uploads only its JUnit file. Run 50724621480
passed all six cases on OpenSSL 3.5.10 and 4.1.1 at fb230bd0.
See [interoperability evidence](../../.agents/audits/interoperability/INTEROPERABILITY.md).

## Fixture policy

- Only deterministic inputs are checked in: field layouts, length framing,
  SHA-256 checksum prefixes, protocol constants and ASCII handshakes.
- Inputs containing signatures, session keys, tags or identities are captured
  by the user from the reference build and stored outside this repository, or
  committed only after the private material is removed.
- Valid and malformed inputs are separate directories. Corpora are bounded.
- Every case has `provenance.spec`, `provenance.java` (`path`, `line`,
  `contains`) and `sha256`. The validator re-checks the Java citations against
  the pinned checkout.
- A Java capture is evidence, not a specification. If Java and the spec
  disagree, record both; do not silently accept Java behavior.
- Do not invent expected Java output. The expected JSON in a case describes
  the fields implied by the cited layout and is labelled as a normalized parse.

See [`FIXTURES.md`](FIXTURES.md) for the full matrix, including everything that
still has to be generated by the user's environment.

The 2026-10-20 functional-parity increment added focused in-process tests for
SSU2 PathChallenge timing, runtime ML-KEM provider gating, RSA identity
verification, fail-closed SU3 defaults, SAM framing/control grammar, I2CP
identity-hash routing keys, address-book case handling and torrent resume/
tracker behavior. Those are CTest regressions, not Java differential evidence:
the Java harness still needs captured signed/fixture material and an isolated
run before any row is promoted from static to validated.

## Runbook

Commands below are runbooks for manually dispatched CI only. No command was
executed for the 2.14.1 target update. Dynamic sections require a disposable,
network-isolated environment.

### 1. Reference and fixture checks — manual CI

```sh
I2P_JAVA_REFERENCE=/var/tmp/i2p-java-2.14.1 \
  tests/interop/check-reference.sh
I2P_JAVA_FIXTURE_REFERENCE=/var/tmp/i2p-java-2.13.0 \
  tests/interop/check-vectors.pl
```

### 2. C++ unit / malformed tests — NOT EXECUTED

```sh
cmake -S build -B build-output -G Ninja \
  -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-output --target \
  test-protocol-bounds test-routerinfo-firewall test-blinding test-eddsa \
  test-aeadchacha20poly1305 test-elligator
ctest --test-dir build-output --output-on-failure \
  -R 'test-(protocol-bounds|routerinfo-firewall|blinding|eddsa|aeadchacha20poly1305|elligator)'
```

Negative/malformed categories are listed in `FIXTURES.md` §1–§9. The checked-in
vector cases are exercised through `interop-vector-peer` (CTest
`interop-vectors`); the Java router mixed-network lane remains opt-in through
the manual `build-linux.yml` `java_mixed_interop` input.

### 3. Fuzzing — NOT EXECUTED

```sh
cmake -S build -B build-fuzz -G Ninja \
  -DBUILD_TESTING=ON -DWITH_FUZZERS=ON \
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-fuzz --target fuzz-protocol-bounds fuzz-http-parser fuzz-tui-protocol

# Convert checked-in hex vectors to a raw libFuzzer corpus.
mkdir -p /tmp/opencode/interop-corpus/protocol-bounds
for f in tests/interop/vectors/malformed/*.hex; do
  perl tests/interop/hex-to-binary.pl "$f" \
    > "/tmp/opencode/interop-corpus/protocol-bounds/$(basename "$f" .hex)"
done
build-fuzz/fuzz-protocol-bounds \
  -max_total_time=60 -artifact_prefix=/tmp/opencode/interop-artifacts/ \
  /tmp/opencode/interop-corpus/protocol-bounds
```

Do not add the fuzz targets to the default build or to CTest.

The hex converter rejects odd-length or nonhexadecimal input before writing
output; it caps source text at 16 MiB rather than silently packing malformed
bytes.

### 4. Isolated SAM / I2CP loopback — NOT EXECUTED

An authorized CI run can also replay individual HELLO vectors in the
same isolated network namespace with privileges dropped. A private netid
alone leaves other networking available. Use a fresh disposable profile
with NTP, UPnP, address book persistence and reseeding disabled.

```sh
perl tests/interop/clients/sam-stream-exchange.pl --check-isolation || exit 1
umask 077
profile=$(mktemp -d) || exit 1
printf '%s\n' 'ipv4 = true' 'ipv6 = false' 'nat = false' \
  'nettime.enabled = false' 'upnp.enabled = false' 'reseed.disable = true' \
  'addressbook.enabled = false' 'persist.addressbook = false' >"$profile/i2pd.conf"
build-output/i2pd \
  --datadir="$profile" --conf="$profile/i2pd.conf" \
  --netid=42 --host=127.0.0.1 --address4=127.0.0.1 \
  --httpproxy.enabled=0 \
  --socksproxy.enabled=0 \
  --bob.enabled=0 --i2pcontrol.enabled=0 \
  --tui.enabled=0 \
  --sam.enabled=1 --sam.address=127.0.0.1 --sam.port=17656 \
  --i2cp.enabled=1 --i2cp.address=127.0.0.1 --i2cp.port=17654
```

The supervisor removes the profile after the router stops. Replay the
checked-in SAM hello vectors from the same namespace while it is running.

```sh
for f in tests/interop/vectors/valid/sam-hello-*.txt; do
  perl tests/interop/sam-stream-send.pl 127.0.0.1 17656 "$f"
done
```

The sender accepts only `127.0.0.1`, caps requests at 64 KiB and replies at
8 KiB, and applies a ten-second total deadline. It accepts only HELLO VERSION
requests and prints the fixture name plus the allowlisted HELLO REPLY result
and optional numeric version. Unexpected fields, including MESSAGE, fail
without exposing peer text. Valid exchanges return zero, including NOVERSION
and I2P_ERROR; inspect the visible result to determine negotiation success.
Malformed replies, EOF without a reply, and timeouts return nonzero.

For I2CP, connect a client to `127.0.0.1:17654` and send the checked-in
`i2cp-hostlookup-hash` / `i2cp-blindinginfo-hash` messages. A raw I2CP session
must first send `CreateSessionMessage`; the checked-in messages are body-level
vectors for the parser target, not a complete session script.

To compare against Java, start the Java router separately on a different
loopback port and point the client at it. The harness does not build Java; use
the reference's own procedure (`ant build` or the Gradle wrapper) in a
throw-away directory.

### 5. Isolated router-to-router NTCP2 / SSU2 — NOT EXECUTED

Requirements:

- two disposable hosts or two loopback addresses (for example `127.0.0.2` and
  `127.0.0.3`), never the public interface;
- the same private netid on both sides (`--netid=42` for openi2pd,
  `router.networkID=42` in Java's `router.config`);
- reseed disabled and no address-book subscriptions;
- a pre-seeded `netDb/routers/` containing only the two RouterInfos, or a local
  test driver that injects them. Do not use public reseed or public peers.

Start openi2pd with an explicit private address and no reseed:

```sh
build-output/i2pd \
  --datadir=/var/tmp/i2pd-interop \
  --netid=42 \
  --host=127.0.0.3 --port=17601 \
  --address4=127.0.0.3 \
  --reseed.disable=true \
  --sam.enabled=0 --i2cp.enabled=0 \
  --httpproxy.enabled=0 --socksproxy.enabled=0 --bob.enabled=0 \
  --tui.enabled=0
```

Start the Java reference with the same netid and its own loopback address,
using the reference's built classpath and a disposable config:

```sh
mkdir -p /var/tmp/i2p-java-interop
printf 'router.networkID=42\n' >> /var/tmp/i2p-java-interop/router.config
java -cp '/var/tmp/i2p-java-2.14.1/lib/*' \
  -Di2p.dir.base=/var/tmp/i2p-java-2.14.1 \
  -Drouter.configLocation=/var/tmp/i2p-java-interop/router.config \
  net.i2p.router.RouterLaunch
```

Seed exchange (paths depend on the reference packaging; verify them before
running):

```sh
# Copy only the two test RouterInfos between the two netDb directories, then
# restart both routers. Never copy a public netDb snapshot.
ls /var/tmp/i2pd-interop/netDb/routers/
ls /var/tmp/i2p-java-interop/netDb/routers/
```

Then exercise, on the loopback link only:

- NTCP2 `v=2` and PQ `v=4` establishment, reconnect, and termination;
- SSU2 TokenRequest/Retry/SessionRequest/SessionCreated/SessionConfirmed,
  relay `ver=2`, peer test, path challenge/response, MTU/IPv6;
- SSU2 fragments 1..15 and 32 KiB message reassembly;
- ACK ranges, lost ACK0, duplicate packet 0;
- wrong-netid packets (must be rejected with reason 21).

Capture normalized observations: address family, negotiated version, PQ flag,
packet/connection IDs, block types and lengths, fragment counts, ACK ranges,
reason codes. Store no live keys.

### 6. Ratchet, Streaming, Datagram, SAM and I2CP end-to-end — NOT EXECUTED

Use the same isolated pair or a local client against the Java router:

- ratchet NS (minimum 103 bytes), DateTime skew −5/+2 minutes, duplicate
  ephemeral replay, NSR retransmission and PQ NSR;
- Streaming SYN/SYN-ACK/RESET/close;
- Datagram2 minimum 429 bytes, offline signatures, options; Datagram3 first
  contact without a cached LeaseSet;
- SAM 3.0/3.1/3.2/3.3 session, stream, forward, accept and raw modes;
- I2CP HostLookup types 2/3/4 and BlindingInfo type 42.

Record each result with the case ID from `FIXTURES.md`, the build commit, the
router versions, the netid and the exact capture file. A run without those is
not reproducible evidence.

## Known gaps exposed by the checked-in vectors

These are real divergences or unverified areas; the fixtures do not hide them:

| Case | Divergence |
|---|---|
| `i2np-header-bad-checksum` | Historical DatabaseLookup fixture. Java 2.14.1 uses the fast reader for this type and verifies the saved byte when converting an opaque message at a zero-hop inbound gateway. The ordinary tunnel-build reader checks it immediately. Native `test-i2np-dispatch-policy` distinguishes those paths. NTCP2/SSU2 compact headers carry no checksum. Runtime comparison is pending. |

MetaLeaseSet, DLM `0x12`, DSRM sender binding, tunnel-build windows, floodfill
RouterInfo freshness, SAM 3.2 framing, I2CP BlindingInfo, Datagram3 first
contact and Datagram2 offline emission now have static C++ implementations; they
still need Java-generated vectors and dynamic runs. Their fixtures are listed as
**Capture** or **Dynamic** in `FIXTURES.md`; none is claimed as passing.

## Safety rules

- Use a private loopback namespace/container or two disposable VMs.
- Do not reseed from, publish to, or connect to the public I2P network.
- Do not copy the Java tree into this repository or package it.
- Keep router data directories and Java configuration outside the checkout.
- Treat Java's accidental behavior as evidence, not as a specification; cite
  the specification before changing a wire format.
- Never accept invalid signatures, AEAD tags, lengths, or peer identities to
  make a test pass.
- Do not commit private keys, live router identities, session tags or
  unredacted public-network captures.

## What remains for the user's build environment

1. Build openi2pd with `-DBUILD_TESTING=ON` and run the existing unit/malformed
   targets (not executed here).
2. Build the optional Clang fuzz targets and run them with a time limit.
3. Build `interop-vector-peer` and run `check-vectors.pl --binary ...`; for
   the mixed Java/native router exchange, build the Java reference and invoke
   the manual `java_mixed_interop` job or `mixed-router-exchange.sh`.
4. Build the Java reference outside the checkout with its own tooling.
5. Capture the **Capture** fixtures in `FIXTURES.md` with throw-away keys.
6. Execute the loopback matrix and record results; update
   `.agents/audits/interoperability/INTEROPERABILITY.md` from the coordinator side.

Until those steps are done, every dynamic result is **not executed** and no
compatibility claim is validated by this directory.

The hybrid SSU2 data fixture applies HKDFSSU2DataKeys per direction
after the Noise split. Keep at least eight plaintext bytes for two
12-byte protection samples including the tag. Java SSU2Header and the
native mask implementation exchange the protected 16-byte header.
Both receivers reject changes to either half and the tag before accepting
the original at the same sequence. Pipes exclude UDP delivery and
handshake header protection.

## Mixed process shutdown

The mixed-router, proxy and Snark drivers source `stop-process.sh` and wait for each child.
The native daemon must return zero after TERM. Java and the fixture
backends may return zero or the Linux TERM status 143. Forced termination
or an unexpected status fails the exchange before the success marker.
The exit trap performs best-effort cleanup after a failure.
`mixed-child-status` checks the different TERM policies with synthetic
children. A JVM signal exit alone cannot establish durable state recovery.
