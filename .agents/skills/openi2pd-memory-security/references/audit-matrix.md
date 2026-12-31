<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd security audit matrix.
-->
# Memory and security audit matrix

Use with `SKILL.md`. This is a static review map; it does not assert that any
row is currently safe or dynamically validated.

| Surface | Main files | Invariants to check | Prepared regression / lane |
|---|---|---|---|
| NTCP2 | `libi2pd/NTCP2.*` | handshake frame bounds, block ordering, replay windows, pending-handshake limits, padding, data-phase header | `test-ntcp2-handshake-bounds`, `test-ntcp2-session-confirmed-payload`; `memory`, `security` |
| SSU2 | `libi2pd/SSU2*`, `SSU2Session.h` | token/PeerTest parsing, fragment reassembly, ACK/retry state, MTU/address limits, PathChallenge state, introducer snapshots (never iterate `SSUExt::introducers` directly), bounded out-of-sequence fragment/byte chains | `test-ssu2-*`, `test-ssu2-payload-blocks`, `test-protocol-bounds`; `memory`, `security` |
| I2NP/netDb | `I2NPProtocol.*`, `NetDb.*`, `NetDbRequests.*` | length-prefixed messages, DatabaseLookup/SearchReply correlation, pending caps, store replacement, 0x12 structural parse-only/no cleartext reply, 512 exclusion cap fail-closed without partial decode, three-referral search-reply cap | `test-netdb-*`, `test-i2np-database-bounds`, `test-i2np-dispatch-policy`, `test-protocol-bounds`; `memory`, `security` |
| RouterInfo/LeaseSet | `RouterInfo.*`, `LeaseSet.*`, `LeaseSet.h` | 4096-byte RI limit, option/address sections, signature scope, lease freshness, Meta/Encrypted outer layers, bounded candidate selection, embedded IPv4 rejection, Yggdrasil SSU2 exclusion, mutation preserves all candidates | `test-routerinfo-*`, `test-leaseset*`, `test-ssu2-address-negotiation`; `memory`, `security` |
| Router profiles | `Profiling.h/.cpp` | per-instance state lock, canonical publication, endpoint copies, map-only eviction, dirty persistence claims, IO/state lock order; immutable root, process-local IO/cleanup serialization, atomic replacement; cross-process ownership remains open | `test-router-profile-race`, `test-router-profile-storage`; `memory`, `security`, manual TSan |
| Ratchet/Garlic | `ECIESX25519AEADRatchetSession.*`, `Garlic.*`, `Tag.h` | tag/replay budgets, NS/NSR pre-validation, clove requirements, no key/nonce reuse; targeted clove allowlist/nested rejection, ROUTER-mode ECIES/ElGamal local delivery or origin-aware remote forwarding, +20 s remote expiration vs original local/direct, compact rounding/expiration scope | `test-eciesx25519-*`, `test-crypto-audit-bounds`, `test-garlic-clove-policy`, `test-i2np-dispatch-policy`; `memory`, `security` |
| Signatures/PQ | `Signature.*`, `PostQuantum.*`, `Identity.*` | exact key/certificate lengths, algorithm gating, fail-closed unsupported keys, constant-time verification | `test-signature-*`, `test-crypto-*`; `security` |
| Reseed | `Reseed.*` | SU3 RSA/ECDSA/Ed25519/DSA-SHA1 verification default (SHA-1 header+content, 40-byte raw r\|\|s to canonical DER, `EVP_PKEY_verify` with SHA1 md, 1024-bit DSA cert acceptance, provider refusal fail-closed), zip bounds, no unauthenticated install | `test-reseed-zip-bounds`, `test-su3-bounds`, `tests/interop/Su3Exchange.java`, `tests/interop/su3-peer.cpp`; `security` |
| SAM TCP teardown | `libi2pd_client/SAM.*`, `LocalClientTLS.h` | bridge admission failure and shutdown drain must both use the public socket termination API. Keep the private zero-argument completion adapter socket-local. Verify a stalled TLS peer loses its connection as well as its admission slot | `test-sam-stream-lifecycle` |
| IRC client profiles | `I2PTunnel.*`, `SOCKS.*`, `ClientContext.*` | Feed a pipelined SOCKS CONNECT payload through the same IRC filter as later socket reads. Check both directions, handler replacement under ClearHandlers, async buffer lifetime, DCC refusal, partial-line deadline and UDP/RESOLVE/outproxy denial | `test-i2ptunnel-stop`, manual proxy interoperability |
| Client protocols | `libi2pd_client/SAM.*`, `I2CP.*`, `I2PTunnelHTTP.h`, `I2PTunnel.*`, `TunnelConfigParser.h`, `AddressBook.*`, `libi2pd/Streaming.*`, `libi2pd/Datagram.*`, `HTTPProxy.*`, `SOCKS.*` | framing/pipelining, sequential HTTP server keep-alive with bounded pending/queue buffers and fresh backend per request, independent HTTP request/response output lifetime, bounded incremental headers, SOCKS deferred auth input, handshake deadlines, handler cap, resolver identity/nonce/expiry binding, version gates, buffered-byte limits, subscription TLS/redirect bounds; verified AddressBook properties as passive data persisted in bounded `#prop` rows with UTF-8 sizes/line caps and malformed-row pruning; proxy.i2p fixed local replies, 503 outproxy exhaustion, b32 502/504/400 thresholds, single-label clearnet refusal, supercookie Domain filtering; Java 2.14.1 tunnel config import alias normalization fail-closed (conflicts/malformed mapped values, delayOpen TCP/IRC exclusive-private lifecycle vs rejected proxy/UDP/Streamr, useSSL listener/backend vs rejected unsupported, DCC opt-in inert, residual options unmapped) | `test-sam-*`, `test-datagram-*`, `test-streaming-*`, `test-http-*`, `test-i2ptunnel-http`, `test-i2ptunnel-server-http`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`, `test-tunnel-config-input`, `test-i2cp-delivery-status`, `test-addressbook-actions`, `test-addressbook-persistence`, `test-addressbook-case`, `test-addressbook-subscription-tls`, `test-addressbook-subscription-redirects`, `fuzz-http-parser`; `security`, client hardening tests also `memory` |
| Mail MIME / POP3 | `mail/Mime.h`, `Mail.h`, `Imap.h`, `Smtp.h`, `AppWorkspace.h`, `main.cpp` | zero-byte POP3/IMAP selection and read, no DELE or blind retry, empty subject/body headers valid on wire, move-only message full metadata/body/attachment/protected-wire wipe, display-safe UTF-8 and mailbox labels (controls/bidi/U+2065/leading zero-width rejected), RFC 2231 contiguous homogeneous display labels, PGP/MIME security leaves non-exportable | `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`, `test-mail-workspace`; `memory`, `security` |
| BOB / I2PControl | `libi2pd_client/BOB.*`, `daemon/I2PControl.*`, `daemon/I2PControlCredential.h`, `daemon/I2PControlCertificate.h` | SEC-4503: no credential operands in logs, PBKDF2-HMAC-SHA256 credential artifact (not bcrypt), absence-marker spoof rejection, ambiguous-write lock, cleansed credential buffers, weak callback ownership, stopped-state rearm guard, bounded TLS admission/tokens, async header/body deadlines, provisioned TLS leaves read-only without replacement, create-only absent-pair `AtomicCreatePrivate` publication, private single-link/DACL and TOCTOU checks (Windows share/reparse and post-read identity/time/DACL recheck), malformed-vs-mismatch classification, fixed path/secret-free diagnostics, delegated read-only, no self-join on the io thread, tunnel snapshots in admin handlers | `TestCertificateArtifactPolicy` in `test-i2pcontrol-credential`, `test-i2pcontrol-parity`, `test-artifact-storage`, `test-datastorage-worker`, `control-security-static`; `memory`, `security`; manual TLS slow-client and ASan/TSan lifecycle |
| Torrent | `Torrents*`, `TorrentsDHT.*`, `TorrentsComments.*` | bencode nesting/counts, info-hash binding, path containment, peer caps, token/ID binding, privacy suppression, distinct 8 MiB local vs 1,638,400-byte BEP 9 metadata ceilings, tracker phase deadlines/retransmission ladder, `TorrentFile` handle serialization, disk-plan/service-commit `InitTorrentFiles` split | `test-torrent*`, `test-torrents-*`, `test-torrents-admission`; `memory`, `security`, `torrent` |
| Secret containers | `libi2pd/SecureBytes.h`, `Identity.*`, `CryptoKey.*`, `Destination.*` | full-capacity wipe on destruction/clear/assign/resize/reallocation/move, 16 MiB cap, no implicit vector/string escape, strong exception safety; residual string/vector APIs remain open | `test-secure-bytes`; `memory`, `security`, sanitizer lanes |
| IPC/privsep | `privsep/*`, `daemon/*` | frame size/type/id, peer credentials, descriptor passing, queue pressure, restart/lifecycle; Linux cgroup-v2 env contract (all three unset disables, present empty/malformed/incomplete fails closed) applied after capability drop before Landlock/seccomp, supervisor bootstrap namespace/no-Landlock boundary and non-transactional partial-application caveat | `test-privsep-*`; `ipc`, `security`, `platform` (not every target carries `memory`) |
| String/format safety | `AddressFormat.h`, `util.cpp`, `Log.*` | no `sprintf`/`strcpy`/`strcat`/`strncpy`; bounded IPv4/IPv6/scope formatting; `CopyString` exact destination; Asio snprintf fallback | `test-address-format`, `test-util-copy-string`, `build-system-static`; `memory`, `security` |
| Transport lifecycle | `Transports.*`, `TransportConnector.h` | Start/Stop ordering, timer/server/peer lifetime, connector non-owning context, reserved/priority rules | `test-transport-connector`, `test-runnableservice-lifecycle`; `unit` |
| Cooperative cancellation | `daemon/TuiServer.cpp`, `Transports.*` | stop token reaches every bounded wait, `request_stop` before `join`, no detached joinable worker except documented self-stop path | `test-modern`, TUI/transport lifecycle lanes; sanitizer pending |
| Logging | `libi2pd/Log.*` | 8192-byte text cap, 8192-record queue, 512-record recent ring, counted drops, no control-character injection | `test-log-lifecycle`, `fuzz-log-record`; `memory`, `security` |
| TUI protocol | `libi2pd/TuiProtocol.h`, `daemon/TuiServer*`, `tui/*` | bounded requests, typed admin queue, no raw paths/pointers, peer authorization; command registry scope/shortcut and NetDb panel key ownership, `ClearProjection` before session actions, LineEditor secret-field history/undo/kill-ring wiping | `test-tui-*`, `fuzz-tui-protocol`; `tui`, `ipc`, `fuzz` |
| Android JNI/SAF | `android/app/src/main/cpp/*`, `I2PD_JNI.java`, SAF broker/AIDL | worker-only JNI, bounded snapshots, URI authority, generation fencing, provider failure, no URI-to-path fallback; internal-first data dir with bounded legacy validation/migration, SHA-256 snapshot, fsync, cross-process lock, tombstone cleanup and status/About propagation | Android unit/instrumentation + native tests, `RouterDataDirPolicyTest`; CI device lane pending |

## Finding template

Record:

- ID and severity;
- trust boundary and input source;
- exact file/function/line;
- preconditions and failure mode;
- fix or planned fix;
- regression test and sanitizer/fuzz lane;
- residual risk and whether a spec change is required.

## Review sequence

1. Trace input length and ownership from ingress to use.
2. Check arithmetic before allocation/indexing, then check error propagation.
3. Check side effects and partial state before validation.
4. Check concurrent access and shutdown.
5. Check secret/key lifetime and logging.
6. Check the negative path: reject, close, stop, or fail closed.
7. Check tests assert the negative behavior, not only the happy path.

## CI notes

- ASan+UBSan and TSan are separate manual jobs; do not assume one covers the
  other.
- Fuzz smoke is not proof of memory safety; the workflow runs bounded inputs.
- A compile-only result is not a security validation. Keep the task at
  `Pending CI tests` until the relevant lane passes.

CONC-011 uses `test-datagram-receiver-lifecycle` for registration identity,
external drain and reentrant/cross-slot reset. Callback-context reset returns
false and is not a destruction barrier. CONC-012 uses `test-tunnels-restart`
and `test-netdb-stop-admission` for queue closure/drain; the latter fixture
opens admission with a paused worker, without network/storage startup.
ANDROID-019 uses `ServiceOwnerEpochTest` for stale callbacks/submissions,
retirement and accepted-work/stop/new-owner FIFO order. All require manual CI.
