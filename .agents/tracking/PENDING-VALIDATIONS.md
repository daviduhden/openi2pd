<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: pending manual validation campaign.
-->

# Pending validations

## VALIDATION-0435 through VALIDATION-0438

The [source and platform matrix](../../docs/ci/PENDING-VALIDATIONS.md)
covers host entry points, directory contention, SSU2 associations and
referrals. All require supervisor approval on an exact published revision.

## VALIDATION-0424 through VALIDATION-0434

Use the [case register](../../docs/ci/PENDING-VALIDATIONS.md) for this group.
Resolve the Linux [environment prerequisites](../../docs/ci/SUPERVISOR-APPROVAL.md)
before considering a campaign. All eleven cases await supervisor approval.

## REG-423 — Pending CI compilation and tests

REG-422 reached main as `b2aa4621b`. Agent Knowledge Validation and
OpenBSD passed. See the [inventory](../../docs/BUILD-REGRESSIONS.md)
for the Linux and Windows failures. Assess these fixes on a new SHA.

| Scope | Manual evidence needed |
|---|---|
| Agent Knowledge Validation and Validation | cgo command mutations, manual section order, SSU2 timer restart under sanitizers |
| OpenBSD and packaging | CTest, credential cases, installed manuals, port staging and provenance |
| Linux and OpenSSL 3.x/4.x | Enable linux_floor_toolchains for both cgo links. Match floor-source.sha to HEAD and check SSU2 exchange after restart. |
| Windows | Verify the CHM, Clang64 and MSVC lifecycle tests. Repeat terminal resize interactively on both terminal backends. |
| Android | JVM stream and asset tests, JNI, Lint, API 29 UI. Exercise failed extraction and retry on both storage roots. |

## Documentation and formatting follow-up

The documentation edits landed through `f3d996c28` after `2d41b35c2`.
Carry the checks below forward with REG-422.

| ID | Pending CI tests | Acceptance evidence |
|---|---|---|
| DOC-SPLIT | Agent maintenance and Validation | Instruction contracts, worktree and range checks, navigation, links and locale examples |
| DOC-SPLIT | Packaging, Linux, OpenBSD and Windows | Installed guide and notice inventory, no internal ledgers, mandoc output and offline CHM topics |
| FMT-01 | Validation and package jobs | Formatted source fixtures and negative controls, service profiles, cleanup and package callbacks listed in TODO |

## REG-421

| ID | Component | SHA | Workflow | Platform | Priority | Reason | State |
|---|---|---|---|---|---|---|---|
| REG-421 | Native codecs and cgo | 57607effb | Linux, OpenSSL, OpenBSD, Validation | Native | P1 | Complete member checks, mixed peers and SWIG linkage | Pending CI tests |
| REG-421-W | Pipe admission | 54704998f | Windows | MSVC and MSYS2 | P1 | Require actual invalid client before rearm | Pending CI tests |
| REG-421-A | SAF | c8cb3653f | Android | API 29 | P1 | Separate executor saturation from provider recovery | Pending CI tests |
| REG-421-H | ELF paths | 73188fde4 | Homebrew formula | Linux | P1 | Reject empty paths before launch and record CPU | Pending CI tests |

The SHA column identifies the introducing changes. Compare dispatch
results against the full published head before recording validation.

## DOC-SPLIT (historical prepublication status)

Local implementation through 99235842d. Include these checks in the
release matrix on the final published revision.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | State |
|---|---|---|---|---|---|---|---|
| DOC-SPLIT-1 | Policies and skills | 99235842d | agent-maintenance.yml | Linux | P1 | Validator worktree and range scopes, Perl contract suite | BLOCKED |
| DOC-SPLIT-2 | Guides and references | 99235842d | validation.yml | Linux | P1 | Links, navigation, branding, upstream pins, skills, legal and language contracts | BLOCKED |
| DOC-SPLIT-3 | Installed documentation | 99235842d | packaging.yml, build-linux.yml | Linux | P1 | File inventory, notices, public Markdown and absence of operational tables | BLOCKED |
| DOC-SPLIT-4 | Native manuals | 99235842d | build-openbsd.yml, build-windows.yml | OpenBSD and Windows | P2 | Review mandoc and HTML Help rendering separately | BLOCKED |

## REL-420

The [4.2.0 release evidence](../../docs/releases/4.2.0.md#release-evidence)
supersedes prepublication requests for the scenarios covered below.
The managed CodeQL exception was limited to the release campaign.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | State |
|---|---|---|---|---|---|---|---|
| REL-420 | Full release | 083c2f2357a6ffb9a871787410053f7f80e20a60 | All 18 checklist workflows | All maintained targets | P0 | Signed tag and release evidence | Validated by CI |
| REL-420-INT | Mixed exchange | 083c2f2357a6ffb9a871787410053f7f80e20a60 | build-linux.yml | Linux OpenSSL 3 and 4 | P0 | Payloads, refusals and exit statuses | Validated by CI |
| REL-420-APK | Production signing | 083c2f2357a6ffb9a871787410053f7f80e20a60 | build-android.yml | arm64-v8a | P0 | Published SHA and protected reviewer approval | Validated by CI |
| REL-420-UPGRADE | Daemon recovery | 083c2f2357a6ffb9a871787410053f7f80e20a60 | release-preparation.yml | Linux | P0 | Verify baseline keys and applied bandwidth after two candidate starts | Validated by CI |
| REL-420-SOCKS | Proxy reply and deadline | 083c2f2357a6ffb9a871787410053f7f80e20a60 | validation.yml, build-linux-openssl3.yml | Linux | P0 | Check long bound names, port truncation and deadline handling | Validated by CI |
| CFG-BANDWIDTH | Rate limits and generation guards | 083c2f2357a6ffb9a871787410053f7f80e20a60 | validation.yml, build-linux-openssl4.yml | Linux | P1 | Test conversions, congestion above 4 GiB/s and stale timer callbacks | Validated by CI |

## December 26 follow-up (historical requests)

The SHA identifies the integrated implementation before tracking edits.
Record the actual published SHA separately when approved. A changed
implementation requires revalidation.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | State |
|---|---|---|---|---|---|---|---|
| DB-DEC26 | Database delivery | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml | Linux, OpenBSD, Windows | P0 | Lookup and store boundary tests | AWAITING_SUPERVISOR_APPROVAL |
| LS-DEC26 | LeaseSet credentials | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | validation.yml | Linux sanitizers | P0 | Cache, abandoned handler and request retirement | AWAITING_SUPERVISOR_APPROVAL |
| AND-DEC26 | Runtime services | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-android.yml | Android JVM | P0 | Four rows and 1024-character cap | AWAITING_SUPERVISOR_APPROVAL |
| SNARK-009 | SAF | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-android.yml with android_ui=true | API 29 x86_64 | P0 | Ambiguous grant commit and native handle isolation | AWAITING_SUPERVISOR_APPROVAL |
| BREW-DEC26 | Installed formula | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | homebrew-formula.yml | Linux ARM64 and x86_64 | P1 | Resolve repeated exit 132 | AWAITING_SUPERVISOR_APPROVAL |
| DB-DEC26-REF | Vector peer | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-linux.yml | Linux | P1 | Compare typed DLM corpus and negative cases | AWAITING_SUPERVISOR_APPROVAL |
| AK-DEC26 | Agent knowledge | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | agent-maintenance.yml, validation.yml | Linux | P2 | Check skills, policy and CI contracts | AWAITING_SUPERVISOR_APPROVAL |

## Earlier campaigns

The entries below are **Awaiting supervisor approval**. No development
agent may dispatch, rerun or cancel these workflows. Static inspection
and source-contract checks are not dynamic validation. Record the exact
run ID, job, commit SHA, platform and artifact digest when the supervisor
approves and executes a lane.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | State |
|---|---|---|---|---|---|---|---|
| VAL-001 | Native build, full CTest and OpenSSL 3.x/4.x branches | next published `main` | `build-linux.yml`, `build-linux-openssl3.yml`, `build-linux-openssl4.yml` | Linux GCC/Clang | P0 | Validate all current static changes including recent Sybil/Identicon/runtime-service work | AWAITING_SUPERVISOR_APPROVAL |
| VAL-002 | OpenBSD build, portable tests | next published `main` | `build-openbsd.yml` | OpenBSD amd64 | P0 | Validate libc++/LibreSSL and pledge/unveil changes | AWAITING_SUPERVISOR_APPROVAL |
| VAL-003 | Windows build and targeted tests | next published `main` | `build-windows.yml` | Windows MSVC/MSYS2 | P0 | Validate Win32 IPC and cross-platform compilation | AWAITING_SUPERVISOR_APPROVAL |
| VAL-004 | Android arm64/x86_64 build, JVM tests and Lint | next published `main` | `build-android.yml` | Android API 29 floor | P1 | Validate Java 25/D8, SAF, JNI and runtime-administration changes | AWAITING_SUPERVISOR_APPROVAL |
| VAL-005 | Sanitizers and bounded fuzzing | next published `main` | `validation.yml`, `crypto-tsan.yml` | Linux ASan/UBSan/TSan | P1 | Validate lifetime, concurrency, secret cleansing and fuzzer regressions | AWAITING_SUPERVISOR_APPROVAL |
| VAL-006 | Packaging and service contracts | next published `main` | `packaging.yml`, `debian-derivatives.yml`, `arch-artix.yml`, `rpm-distribution.yml`, `homebrew-formula.yml`, `apparmor-reproducibility.yml` | Distribution matrix | P1 | Validate manifests, services, static package and AppArmor/SELinux compilation | AWAITING_SUPERVISOR_APPROVAL |
| VAL-007 | Agent knowledge and security checks | next published `main` | `agent-maintenance.yml`, `security.yml` | GitHub runner | P2 | Validate instruction, documentation, workflow and legal/security contracts | AWAITING_SUPERVISOR_APPROVAL |
| VAL-008 | Bidirectional Java/native interoperability | next published `main` | `build-linux.yml` with `java_mixed_interop=true` | Loopback private netid 42 | P1 | Validate Java-to-native and native-to-Java I2CP exchange and the prepared I2PTunnel/proxy HTTP/SOCKS/client-tunnel matrix after approval | AWAITING_SUPERVISOR_APPROVAL |
| VAL-009 | Android API 29 UI/instrumentation | next published `main` | `build-android.yml` with `android_ui=true` | Emulator x86_64 | P2 | Validate device UI, accessibility, SAF and runtime administration | AWAITING_SUPERVISOR_APPROVAL |
| VAL-010 | Enforcing AppArmor/SELinux and real package installation | next published `main` | manual distribution/VM lanes | Hardened Linux VM | P2 | Validate enforcing policy, package lifecycle and service start/stop | AWAITING_SUPERVISOR_APPROVAL |
| VAL-011 | Local Gentoo, Nix/NixOS and GNU Guix template host validation | next published `main` | manual host lanes (no automation workflow) | Gentoo/NixOS/Guix hosts | P2 | Validate ebuild/emerge/pkgcheck, nix-build/nixos-rebuild, guix build/guix system and templates without publishing | AWAITING_SUPERVISOR_APPROVAL |
| VAL-012 | Windows compiled manual, installer upgrade/uninstall and runtime-licence staging | next published `main` | manual Windows packaging lane | Windows 10+ x86_64 | P2 | Validate openi2pd.chm input, installer/upgrade/uninstall/APPDATA preservation and runtime licence checks | AWAITING_SUPERVISOR_APPROVAL |

## Historical batch coverage (December 25d static)

Prepared tests awaiting manual execution include new `test-blind-cache`;
extended `test-torrents-creator`, `test-torrents-scheduler`,
`test-tui-protocol`, `test-tui-terminal`,
`test-addressbook-{admin,merge,persistence}`, `test-artifact-storage`,
`test-datastorage-worker`, `test-i2cp-session-lifecycle`,
`test-sybil-analysis`, `test-blocklist-enforce`,
`test-router-profile-{storage,race}`, `test-netdb-dsrm-correlation` and
Android `TorrentControlTest`/`TorrentMetadataJniTest`. Static source
pins are in `tests/check-control-security.cmake`; these are compile-free
checks, not dynamic validation.

## Historical batch coverage (December 25e static)

The next supervisor-approved matrix should additionally cover the
December 25e changes: `test-sybil-persistence`, `test-sybil-integration`,
`test-blind-cache`, protocol-v8/storage tests (`test-privsep-protocol`,
`test-artifact-storage`, `test-datastorage-{protocol,client,worker}`),
`test-torrents-{creator,admission}`, `test-tui-protocol`,
`test-tui-terminal`, `test-netdb-store-lookup-hardening`,
`test-leaseset-encrypted-freshness`, `test-destination-leaseset-session`,
`test-i2cp-{blinding-info,b33-lookup}` and Android
`TorrentControlTest`, `TorrentMetadataJniTest`, `RuntimeAdminPolicyTest`,
`RouterControlOpTest`, `RouterControlCodecTest`,
`RuntimeAdminParityTest`. Android UI/instrumentation and Linux/OpenBSD
data-storage worker listing/Sybil artifact paths are specifically pending.
These are Prepared / Pending CI tests, not dynamic validation evidence.

## Historical batch coverage (December 26 static)

The next supervisor-approved matrix should additionally cover the
December 26 changes: ratchet pending timestamp and RouterInfo cached-reply
tests; Windows supervisor/monitor and capability tests; Android JNI role
matrix, brokerized SAF creation JVM/instrumentation tests and SU3
CheckJNI/device behavior; `test-mail`; `test-i2cp-session-lifecycle`;
NetDb pending LeaseSet lookup/receipt tests; BlindCache and NetDb
persistence/artifact/data-storage/protocol tests; SSU2 policy/control-plane
tests; torrent scheduler/admission/tracker-dispatch/DHT-protocol/request
tests; packaging inventory/service contracts; and the expanded
`check-control-security.cmake` source pins. New local Gentoo/Nix/Guix
templates and the Windows installer contract have no automated host lanes;
they remain pending VAL-011/VAL-012. Static-only status is
Implemented / static, Pending CI compilation and Pending CI tests; no
current-worktree dynamic evidence exists.

## Evidence to retain per approved run

- Exact workflow run ID, job name, event inputs and commit SHA.
- Build logs and compiler/toolchain versions, including the selected
  OpenSSL/LibreSSL provider version.
- JUnit XML, sanitizer/fuzzer outputs and any capability skips with
  their startup reason.
- Package/install artifacts and their SHA-256 digests when packaging is
  selected.
- Failed-job logs and successful sibling job logs if any job fails or
  is stopped before later targets compile.

## Historical evidence boundary

The published 4.1.0 release and the historical `79cf34a95`,
`b41a608d2` and `129e44979` manual matrices remain separate historical
records. They do not validate later worktree changes. See
[the 4.1.0 readiness register](../../docs/release/4.1.0-readiness.md),
[validation history](../audits/parity/validation.md) and
[the regression index](../audits/BUILD-REGRESSIONS.md).
