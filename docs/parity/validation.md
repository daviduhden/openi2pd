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
