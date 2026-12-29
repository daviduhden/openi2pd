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
validator is registered as the static CTest test `interop-static`; the
pure-parser binary `interop-vector-peer` is registered as `interop-vectors`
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

The static fixtures run in CTest as `interop-static` and in the manual Linux
CI job. The `interop` CI job clones the current 2.14.1 target and historical
2.13.0 corpus source into separate temporary read-only directories, runs
`check-reference.sh` for the target and checks corpus provenance against 2.13.0.
The optional `java_mixed_interop` job input runs
`tests/interop/mixed-router-exchange.sh` and `MixedRouterExchange.java` against
a real Java 2.14.1 router and a native router on private netid 42 with
bidirectional I2CP payload delivery. Neither path publishes, downloads into the
repository, or contacts a live public I2P peer.
The same namespace hosts Java SAM on loopback TCP 28657 and native SAM on
TCP 28656 with UDP 28658. Include sam.jar, mstreaming.jar and streaming.jar
on the helper classpath. After I2CP delivery, the same Perl client compares
eight HELLO replies against independent expectations. Preserve the TSV and
both revisions from the job log. This exercises no SAM session or stream.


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

## Isolated I2PTunnel and proxy exchange (not executed)

`tests/interop/tunnel-proxy-exchange.sh`, `I2PTunnelExchange.java` and
`proxy-service-probe.pl` prepare a separate bidirectional I2PTunnel/proxy
matrix. The helpers and probe are **implemented / static** and **not executed**
for the current tree; this is prepared manual-CI coverage, not a compatibility
validation. The manual `tunnel-proxy-interop` job in `.github/workflows/build-linux.yml`
is gated by `java_mixed_interop`, and the workflow, Perl/CMake inventory and
static isolation contracts are prepared; the matrix remains unexecuted.

### Java build prerequisites

Build the pinned Java 2.14.1 reference outside the checkout. The existing
mixed-router job builds `buildCore` and `buildrouter`; this lane additionally
needs the streaming and I2PTunnel jars and the `gnu-getopt.jar` runtime jar when
the reference build produces it:

```sh
reference="$RUNNER_TEMP/i2p-java-2.14.1"
build="$RUNNER_TEMP/i2p-java-build"
classes="$RUNNER_TEMP/tunnel-proxy-classes"
rm -rf "$build" "$classes"
cp -a "$reference" "$build"
chmod -R u+w "$build"
(cd "$build" && ant -q buildCore buildrouter buildStreaming buildI2PTunnelJars)
classpath="$classes:$build/build/i2p.jar:$build/build/router.jar"
classpath="$classpath:$build/build/mstreaming.jar:$build/build/streaming.jar"
classpath="$classpath:$build/build/i2ptunnel.jar"
if [ -f "$build/build/gnu-getopt.jar" ]; then
  classpath="$classpath:$build/build/gnu-getopt.jar"
fi
mkdir -p "$classes"
javac -proc:none -encoding UTF-8 -cp "$classpath" \
  -d "$classes" tests/interop/I2PTunnelExchange.java
```

The build host needs the JDK, `ant`, `gettext`, `perl`, `git` and
`ca-certificates` already used by the manual Linux workflow. The reference
checkout remains read-only; build in a writable copy outside the repository.
`MixedRouterExchange.java` is not needed by this script; the helper implements
its own `prepare`, `run`, `seed` and `b32` modes.

### Manual invocation

```sh
chmod +x tests/interop/tunnel-proxy-exchange.sh
timeout --kill-after=30s 2400s tests/interop/tunnel-proxy-exchange.sh \
  "$PWD/build-tunnel-proxy/i2pd" "$reference" "$classpath" java
```

The fifth optional argument overrides the probe path (default: the sibling
`proxy-service-probe.pl`). Use an `i2pd` built with default proxy, client and
server-tunnel support (the opt-in CI job builds `build-tunnel-proxy/i2pd`).
The script owns the fixed loopback port set
28601-28602, 28611-28612, 28654-28655, 28701-28702, 28711-28713, 28801-28802
and 28811-28813; those ports must be free. All temporary router trees, keys,
configurations, markers and backend PID state live under
`${RUNNER_TEMP:-${TMPDIR:-/tmp}}/openi2pd-tunnel-proxy.*` with mode `0700` and
are removed by the `EXIT`/`INT`/`TERM` trap. No private key is written into the
repository, passed as a command-line argument or printed. Synthetic key files
use mode `0600` (`SecureFileOutputStream` or the native private atomic writer)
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

Each side also has six negative controls: its HTTP proxy and SOCKS proxy must
refuse loopback `127.0.0.1`, private `10.0.0.1` (explicit target block in both
implementations) and documentation clearnet `192.0.2.1` (rejected because no
outproxy is configured). Loopback and private targets require HTTP 403 and
SOCKS5 reply 2. With no outproxy, the documentation address requires HTTP
502 and SOCKS5 reply 8 on native, HTTP 503 and SOCKS5 reply 2 on Java.
The probe connects only to the loopback proxy. Both mixed jobs run as the
runner user in a network namespace with only a loopback interface.

The probe uses bounded 64 KiB response/line limits, 150-second positive and
30-second negative deadlines, and retries failed attempts only within that
absolute deadline. Its standard output
is allowlisted to `PROXY_PROBE_OK` plus a fixed mode name and optional numeric
HTTP status/SOCKS reply code; remote response text, payloads, paths and errors
are never echoed. Script progress lines are `MATRIX_CASE <name>` and the final
success line is `TUNNEL_PROXY_OK`. On failure the script prints bounded log
heads/tails to stderr and exits nonzero; the disposable tree is still deleted.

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
See [interoperability evidence](../../docs/INTEROPERABILITY.md).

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

Start one openi2pd router with its public network features disabled. Binding to
loopback and setting a private netid prevents accidental public traffic. The
`bool_switch` options `ipv4`, `ipv6`, `nat`, `reservedrange`, `tunneldiversity`
and `floodfill` do not accept `=value` on the command line; set them in a
private `i2pd.conf` under the disposable data directory (as
`mixed-router-exchange.sh` does).

```sh
mkdir -p /var/tmp/i2pd-interop
build-output/i2pd \
  --datadir=/var/tmp/i2pd-interop \
  --netid=42 \
  --reseed.disable=true \
  --httpproxy.enabled=0 \
  --socksproxy.enabled=0 \
  --bob.enabled=0 \
  --tui.enabled=0 \
  --sam.enabled=1 --sam.address=127.0.0.1 --sam.port=17656 \
  --i2cp.enabled=1 --i2cp.address=127.0.0.1 --i2cp.port=17654
```

Replay the checked-in SAM hello vectors against the local bridge:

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
   `docs/INTEROPERABILITY.md` from the coordinator side.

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

Both Linux drivers source `stop-process.sh` and wait for each child.
The native daemon must return zero after TERM. Java and the fixture
backends may return zero or the Linux TERM status 143. Forced termination
or an unexpected status fails the exchange before the success marker.
The exit trap performs best-effort cleanup after a failure.
`mixed-child-status` checks the different TERM policies with synthetic
children. A JVM signal exit alone cannot establish durable state recovery.
