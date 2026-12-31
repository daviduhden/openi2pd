<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity validation.
-->

# Validation register

Dynamic validation is performed exclusively by manual GitHub Actions
workflows. This document indexes required evidence and distinguishes it
from static inspection.

## Required lanes for a parity increment

| Lane | Workflow | What it establishes |
|---|---|---|
| Native Linux build and CTest | `build-linux.yml` | compile/link, unit and integration tests, install components |
| OpenSSL branches | `build-linux-openssl3.yml`, `build-linux-openssl4.yml` | provider compatibility |
| OpenBSD | `build-openbsd.yml` | LibreSSL, pledge/unveil, libc++ and platform tests |
| Windows | `build-windows.yml` | MSVC/MSYS2 compile, IPC, service and packaging behavior |
| Android | `build-android.yml` | Java 25, JNI, AIDL, SAF and device UI evidence |
| Validation | `validation.yml` | source docs, static contracts, Perl quality, sanitizers, fuzzing |
| Packaging | `packaging.yml` and distribution workflows | package payloads, service/security policy and installation |
| Java interoperability | `validation.yml` / `build-linux.yml` lanes | pinned Java 2.14.1 peers and fixtures |

## Evidence rules

- Link exact run ID, job, commit SHA and platform. A run on an older SHA
  is historical evidence only.
- A passing compile does not establish functional equivalence; record
  test scope and what remained skipped.
- Sanitizer and fuzzer passes are scoped to the executed targets.
- Failed or cancelled jobs and skipped tests must be listed with reason.
- Never present static analysis as runtime validation or invent results
  for unexecuted workflows.

## December 24 static continuation

Compile-free local checks passed: `git diff --check`, changed Perl syntax checks, build-system/services/packaging/SELinux/control-security/ntcp2 static CMake contracts, workflow/shell/doc-link/doc-nav checks, packaging inventory and metadata consistency, and the shared agent-knowledge validator (AK001-AK006). These are not compilation or runtime evidence. Fresh manual CI on the next published main commit remains required for every implementation change.

## December 24 interoperability harness preparation (static)

Prepared but unexecuted for the current worktree:

- CTest `interop-vectors` (`interop-vector-peer`, production I2NP/I2CP/SAM
  parsers) and `interop-reference-vectors` with `--binary`, plus the
  `i2np-header-bad-checksum` accepted `checksum_valid:false` case.
- Manual Linux `interop` job additions for `interop-vector-peer`, exact
  `tests/interop/check-ctest-verdicts.pl` JUnit names, and bidirectional
  `IdentityExchange.java`/`identity-peer --verify` across Ed25519, P-256,
  P-384, P-521 and RSA-2048 with strict DigestInfo defaults.
- Opt-in `java_mixed_interop` / `mixed-interop` job (OpenSSL 3.x/4.x) using
  isolated Java 2.14.1 and native routers on private network ID 42 loopback,
  seeded signed RouterInfo files and exact bidirectional I2CP payloads.
- Focused updated fixtures for RSA default/RawDigest, SOCKS5 RESOLVE port,
  server-tunnel options/defaults, I2PControl knownpeers/status,
  HostLookup timeout, garlic delay/tunnel options, reseed trust split,
  compact I2NP date, and I2PSnark tracker/peer/BEP9/magnet behavior.

These are Prepared / not executed. No compiler, CTest, Gradle, Java peer,
mixed-router exchange, package or workflow ran locally; all remain Pending
CI compilation and Pending CI tests. Open residuals stay listed in
`remaining-work.md`, `TODO.md` and the parity register.

## December 25 static continuation

Status: Implemented / static; Pending CI compilation; Pending CI tests.
No manual workflow was dispatched for this worktree, and no compiler,
CTest, Gradle/device, Java peer, package, service or sanitizer run
exists. The historical 4.1.0 and 2026-12-25 earlier-candidate runs remain
historical evidence only and do not validate these changes.

Prepared but unexecuted on the current worktree:

- New CTest targets registered in `tests/CMakeLists.txt`:
  `test-i2pcontrol-credential`, `test-addressbook-subscription-tls`,
  `test-addressbook-subscription-redirects`,
  `test-i2ptunnel-server-http`, `test-secure-bytes`,
  `test-tui-live-config`, `test-i2cp-delivery-status`.
- Extended tests: `test-i2pcontrol-parity`,
  `test-i2ptunnel-http`, `test-addressbook-subscription-cadence`,
  `test-streaming-limitaction`, `test-eciesx25519-ratchet-session`,
  `test-ratchet-tag-publication`, `test-privsep-protocol`,
  `test-datastorage-client`, `test-datastorage-worker`,
  `test-datastorage-protocol`, `test-router-storage`,
  `test-artifact-storage`, `test-routercontext-update-race`,
  `test-torrents-admission`, `test-torrents-security`,
  `test-torrents-engine-interop`, `test-torrents-verify-parity`,
  `test-torrent-bencode`, `test-tui-protocol`, `test-su3-bounds`,
  `test-tunnelpool-build-backoff`, `test-ntcp2-handshake-bounds`,
  `test-router-profile-race`, `test-i2cp-blinding-info`,
  `test-i2cp-session-lifecycle` and Android `TorrentControlTest`.
- Static pins: `tests/check-control-security.cmake` adds credential,
  artifact, protocol v7, ratchet, SecureBytes, streaming access,
  HTTP keep-alive, subscription TLS/redirect, tracker deadline, BEP 9,
  torrent init split and live-config contracts, and includes
  `tests/check-ci-runtime-contracts.cmake` (not separately modified).
- Documentation/register sanity performed for this batch: TSV column and
  row counts, unique proposal IDs, status/priority totals, test row
  uniqueness, `git diff --check` on the documentation files, and the
  compile-free documentation relative-link/anchor check
  (`perl tools/scripts/check-doc-links.pl docs`: 153 Markdown files OK).
  These are text-only checks, not project compilation, CTest, project
  validator or workflow evidence.

Required dynamic lanes before any `VALIDATED` or `EQUIVALENT` claim:
Linux/OpenSSL 3.x/4.x, OpenBSD, Windows, Android JVM/UI/device,
Validation (source docs, control-security/checkers, ASan/UBSan, TSan,
bounded fuzzing), Packaging/service/distribution and opt-in Java
interoperability/exchange lanes. Global privilege separation, Android
device/UI, SELinux/AppArmor enforcing and package runtime evidence remain
open beyond these pending runs.

## December 25d static continuation

Status: Implemented / partially implemented static; Pending CI
compilation; Pending CI tests. No manual workflow was dispatched and no
local compiler, CTest, Gradle/device, Java peer, package, sanitizer,
validator or project script was run for this continuation.

Prepared but unexecuted:

- New `test-blind-cache`; extended `test-torrents-creator`,
  `test-torrents-scheduler`, `test-tui-protocol`,
  `test-tui-terminal`, `test-addressbook-{admin,merge,persistence}`,
  `test-artifact-storage`, `test-datastorage-worker`,
  `test-i2cp-session-lifecycle`, `test-sybil-analysis`,
  `test-blocklist-enforce`, `test-router-profile-{storage,race}` and
  `test-netdb-dsrm-correlation`; Android `TorrentControlTest` and
  `TorrentMetadataJniTest` extended.
- Static pins in `tests/check-control-security.cmake` cover torrent V2
  metadata bounds, Android JNI signature/SAF envelope/four-catalog strings,
  I2CP request receipts/failure ladder/fudge, Sybil profile/address bans
  and predicate wiring, address-conflict sidecar/TUI verbs, blind-cache
  bounds/no-IO and TUI conflict command grammar.
- Required campaign order and approval rules are in
  [SUPERVISOR-APPROVAL.md](../../workflows/SUPERVISOR-APPROVAL.md),
  [PENDING-VALIDATIONS.md](../../tracking/PENDING-VALIDATIONS.md) and
  [VALIDATION-MATRIX.md](../../../.agents/audits/ci/VALIDATION-MATRIX.md).

The blind-cache integration additionally extends `test-i2cp-blinding-info`,
`test-i2cp-b33-lookup` and `test-leaseset-encrypted-freshness` for shared
store conversion/expiry/rollover, key-only vs destination mapping,
encrypted LeaseSet2 cache decryption/replay and Destination unsolicited/
pending cache fallback (`TEST-2059`). All remain Pending CI tests.

## December 25e validation additions

New/updated prepared tests: `test-sybil-persistence`, `test-sybil-integration`,
`test-blind-cache`, `test-artifact-storage`, `test-datastorage-*`,
`test-privsep-protocol`, `test-tui-protocol`, `test-tui-terminal`,
`test-torrents-{creator,admission}`, `test-netdb-store-lookup-hardening`,
`test-leaseset-encrypted-freshness`, `test-destination-leaseset-session`,
`test-i2cp-{blinding-info,b33-lookup}` and Android `TorrentControlTest`,
`TorrentMetadataJniTest`, `RuntimeAdminPolicyTest`, `RouterControlOpTest`,
`RouterControlCodecTest`, `RuntimeAdminParityTest`. All remain Pending CI
tests; no local compilation, test runner, sanitizer, fuzzer, Gradle/device,
project validator or workflow was run. Protocol is v8 (types 48/49 and
96-byte private selectors with legacy v6/v7 fences); remote CodeQL default
setup remains configured and push stays pending.
