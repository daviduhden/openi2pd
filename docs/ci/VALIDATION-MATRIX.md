<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: manual validation matrix.
-->

# Manual validation matrix

This page summarizes the campaign lanes. Every workflow remains manual
(`workflow_dispatch`); approval is documented in
[SUPERVISOR-APPROVAL.md](SUPERVISOR-APPROVAL.md). The current pending
campaign is tracked in [PENDING-VALIDATIONS.md](PENDING-VALIDATIONS.md).

## Build and test lanes

| Lane | Workflow | Scope | Current worktree state |
|---|---|---|---|
| Linux full | `build-linux.yml` | GCC/Clang, reduced no-BitTorrent build, component install/consumer, optional system OpenSSL 3.0 | Pending CI compilation and tests |
| Linux OpenSSL 3.x | `build-linux-openssl3.yml` | GCC/Clang against OpenSSL 3.x bottle | Pending CI compilation and tests |
| Linux OpenSSL 4.x | `build-linux-openssl4.yml` | GCC/Clang against OpenSSL 4.x bottle | Pending CI compilation and tests |
| OpenBSD | `build-openbsd.yml` | Clang/libc++, LibreSSL, pledge/unveil | Pending CI compilation and tests |
| Windows | `build-windows.yml` | MSVC/MSYS2, Win32 IPC, manual Windows documentation | Pending CI compilation and tests |
| Android | `build-android.yml` | arm64/x86_64 build, JVM tests, Lint, opt-in API 29 UI | Pending CI compilation and tests |
| Validation | `validation.yml` | Source docs, agent checks, ASan/UBSan, TSan, fuzzing | Pending CI compilation and tests |
| Crypto TSan | `crypto-tsan.yml` | Instrumented OpenSSL TSan diagnostic | Pending manual campaign |
| Packaging | `packaging.yml`, `debian-derivatives.yml`, `arch-artix.yml`, `rpm-distribution.yml`, `homebrew-formula.yml`, `apparmor-reproducibility.yml` | Package definitions, service contracts and static artifacts | Pending manual campaign |
| Metadata | `packaging-metadata.yml` | Synchronized version/checksum/recipe metadata | Pending manual campaign |
| Release preparation | `release-preparation.yml` | Deterministic source archives, soak and staging | Pending manual campaign |
| Security | `security.yml` | Dependency review, SBOM and policy contracts | Pending manual campaign |
| Agent knowledge | `agent-maintenance.yml` | Compile-free validator and skill contracts | Pending manual campaign |

Current worktree additions from the December 25e static batch are
included in every lane's pending scope: protocol v8 storage listing/private
selectors, Sybil persistence/config/artifact tests, LeaseSet receipt/cache
regressions, blind-cache codec/marker tests, torrent V3/web-seed/Android
SAF v2/JNI paths, Android conflict and identity visual UI, and TUI
RandomArt.

December 26 static additions are also pending in every lane: upstream
ratchet/RouterInfo tests, Windows monitor/capability tests, Android JNI
role matrix and brokerized SAF v5 creation/device tests, mail POP3/MIME,
I2CP legacy selection, NetDb pending LeaseSet lookups, BlindCache
kind 17/class 24 persistence, SSU2 keepalive, torrent layered budgets,
ordered tracker/DHT propagation, AIMD pipeline, expanded packaging
inventory/checkers and Android/Windows host contracts. New Gentoo/Nix/Guix
host validation and Windows installer/upgrade checks have no automated
lane and remain manual entries VAL-011/VAL-012. See
[PENDING-VALIDATIONS.md](PENDING-VALIDATIONS.md) for prepared targets.

## Interoperability and platform-specific evidence

| Area | Lane / prerequisite | Status |
|---|---|---|
| Java 2.14.1 <-> openi2pd mixed router | `build-linux.yml` with `java_mixed_interop=true` | Prepared, not executed for current worktree |
| Production parser vectors | `interop-vectors` CTest target | Prepared; pending manual CI |
| Identity signing exchange | `tests/interop` Java/native fixtures | Prepared; pending manual CI |
| Android API 29 UI and SAF | `build-android.yml` `android_ui` input | Prepared; device/emulator evidence pending |
| Android signing | Isolated `android-openi2pd-release` environment | Historical 4.1.0 evidence only; current APK pending |
| Enforcing AppArmor/SELinux | Privileged/VM manual lanes | Pending real enforcing evidence |
| Package install/upgrade/service | Manual distribution and VM lanes | Historical evidence only for listed commits |

## Status rules

Do not mark a lane `Validated by CI` from a local build, a source
contract or an earlier commit. Record exact run IDs and artifact digests
in the readiness register after reviewing the completed run.
