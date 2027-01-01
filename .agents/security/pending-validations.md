<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent security pending validations.
-->

# Pending security validations

All local changes remain `AWAITING_SUPERVISOR_APPROVAL` until an exact
published descendant is selected and authorized manual CI runs are
recorded. Do not claim runtime validation from this file. The 4.3.0
automated manual matrix passed on
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08` (including Windows restricted
live worker, sanitizers, packaging reproducibility and Android production
signing); residual manual host/device/visual and optional-client checks
listed below remain pending and are not implied by that CI evidence.

- Platform worker policies: OpenBSD pledge/unveil/imsg (`test-privsep-openbsd-policy`,
  `test-privsep-openbsd-imsg`), Linux seccomp/Landlock/capabilities/admission/cgroups
  (`test-privsep-linux-sandbox`, `test-privsep-protocol`), FreeBSD Capsicum
  (`test-freebsd-capsicum`), Windows token/AppContainer/job/pipe ACL and live
  `RunWindowsWorker` startup with NUL stdio fallback, explicitly applied
  low-integrity pipe label, read-before-impersonate first-frame acceptance and
  retained timeout rejection (`test-privsep-windows-*`), macOS public
  sandbox/XPC boundary, Android
  manifest/JNI/Keystore/SAF/device (`check-android-dialog-authority.cmake`,
  `SecurityStatusTest`, `RouterComponentAuthorityTest`, `UiContractTest`,
  `LocaleResourceTest`).
- Negative isolation tests: storage worker without network, network worker
  without persistent writes, forbidden paths/descriptors/operations,
  restart preserving policy, worker death/backup recovery and no silent
  fallback.
- Privacy/diagnostics: redaction of sensitive fields, no secret in TUI,
  Android logcat, artifacts or test reports; resolver/DNS and clearnet
  fallback negative checks.
- Effective status visibility: TUI `STATE`/Status and Android security
  status reflect active roles and legacy core authority without exposing
  secrets.
- Linux/OpenBSD/FreeBSD/Windows/macOS hardening (SEC-4504/HARDEN-4502/PORT-4505):
  Linux monotonic socket-filter test, cgroup `//`/`///` negative paths and
  short-write handling, capability stage success paths; OpenBSD imsg
  `TooLarge`/endpoint budget/malformed-envelope/O_PATH tests; FreeBSD real
  credential pending-input check; Windows elevated/non-elevated token,
  canonical pipe SID/capability/AppContainer/low-integrity/DACL and
  minimal-environment tests with MSYS2 DLL staging; macOS capability status
  unit test; TUI/CLI ReactOS and worker-marker tests.
- Core security/privacy regressions (SEC-4505): SAM buffered-command read
  guard, BOB asynchronous reply serialization, OTR SMP abort/retry under
  ASan/TSan, HTTP/SOCKS noncanonical numeric host/port forms, Sybil direct
  removal owner/mode/private checks, mail crash-between-link-and-unlink
  stage recovery, ordinary-log path redaction capture and Android
  XML/strong-permission status tests.
- Packaging/example/service (SEC-4506): static/Docker/Homebrew/Guix builds
  with `WITH_HARDENING=ON`, ELF inspection, IRC example identity/port
  verification, Devuan SysV existing-directory owner/mode failures,
  SELinux/AppArmor enforcing-host checks.
- Static audit follow-up (REG-0465–REG-0480, VALIDATION-4508): protocol
  regressions for torrent RPC/comments/DHT/limits/verification, SAM pipelined
  resolution, HTTP/SOCKS canonical IPv6/embedded forms, SSU2 exact-fit/flood/
  DateTime/NewToken/PathChallenge, LeaseSet2 expiry/ASCII property contract, NTCP2
  termination/hidden own lookup, OTR SMP pending-frame delivery, Android
  SAF cancellation/verified-size and UI lifecycle/a11y/theme/exported-permission
  checks, TUI status/i18n, OpenBSD minimal stdio channel promises/O_PATH/imsg,
  directory durability helper across persistence paths, packaging commented
  IRC example parser, MSYS2 DLL closure and Windows minimal-environment flags.
  All remain `AWAITING_SUPERVISOR_APPROVAL`; none is runtime evidence.
- Mail/IRC modernization (REG-0481–REG-0484, VALIDATION-4509): synthetic
  SMTP AUTH LOGIN/PLAIN and RCPT 250/251/252, empty/header-only messages,
  RFC 2231 single/continued labels, safe HTML/links, PGP/MIME leaf
  non-export, move-only cleansing/Windows cancellation and OpenBSD
  `closefrom`; IRC alt-nick, unknown CASEMAPPING, transition cancellation,
  IRCv3 caps/standard replies, Invite/CHGHOST, libotr poll/SMP/nick/reconnect
  with no plaintext fallback; Android safe HTML/Reply All/Invite and
  four-locale resources; build/packaging/workflow/locale checkers. All remain
  `AWAITING_SUPERVISOR_APPROVAL`; none is runtime evidence.
- netDb/LeaseSet/I2CP parity (REG-0485, VALIDATION-4510): pending-LeaseSet
  validation-before-claim and rejected-claim restore, zero-identity refusal,
  hidden own-hash cache/search isolation, LS1 key binding, Java client
  version ordering/overflow and ASCII-only LS2/MetaLeaseSet property contract.
  All remain `AWAITING_SUPERVISOR_APPROVAL`; none is runtime evidence.
- IMAP folder and OpenPGP packaging (VALIDATION-4511): `--imap-folder`
  escaping/UTF-7/UTF-8/EXAMINE-only/no-fallback cases and Fedora/Nix/Guix
  opt-in provider package selection with default router-only builds unaffected.
  All remain `AWAITING_SUPERVISOR_APPROVAL`; none is runtime evidence.
- Documentation/skills/comment review (VALIDATION-4512): public/internal doc
  separation, MkDocs navigation, installed-doc exclusions, skills checks and
  comment-only source review without logic change. Pending manual CI checks;
  not runtime validation.
- Dynamic suites: ASan/UBSan/TSan/LSan, bounded fuzzers, Java/native mixed
  interoperability matrices, package install/service hardening and Android
  API 29/current device runs.

Link individual cases to `VALIDATION-*` rows in
[`tracking/PENDING-VALIDATIONS.md`](../tracking/PENDING-VALIDATIONS.md) and
[`.agents/audits/ci/PENDING-VALIDATIONS.md`](../../.agents/audits/ci/PENDING-VALIDATIONS.md).
