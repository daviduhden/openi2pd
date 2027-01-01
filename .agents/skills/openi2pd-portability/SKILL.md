---
name: openi2pd-portability
description: Use when changing optional Windows desktop applications, shared platform adapters, capability matrices or experimental ReactOS and FreeDOS portability boundaries, excluding Linux and OpenBSD worker mechanics and TUI presentation.
---

# openi2pd portability and optional applications

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd portability

Use the shared terminal, route-guard, local-socket, private-storage, console
and credential adapters from `applications/` for optional desktop clients.
Do not link router archives into `i2pd-mail` or `i2pd-irc`. Windows clients
use the same protected local named pipe, bounded worker pool and private ACL
rules as the TUI; a missing capability refuses the operation, never falls
back to a weaker transport, plaintext or broad filesystem access.

Read the [platform matrix reference](references/windows-optional-applications.md)
and the [experimental boundary reference](references/experimental-platforms.md)
before changing a platform claim. Keep the capability matrix vocabulary in
`applications/PlatformCapabilities.*` and `docs/platforms/compatibility.md`
identical. ReactOS and FreeDOS are never "validated" from source review;
macOS remains source-only with credential protection/privilege separation
reported `BLOCKED_BY_PLATFORM` until a validated Keychain/sandbox/XPC
backend exists.

## Activate when

Use this skill for Windows mail/IRC/OTR/OpenPGP adapters, shared optional
application infrastructure, capability detection, experimental ReactOS
Win32 source paths or FreeDOS portability decisions. Use
`openi2pd-linux-windows` for kernel/worker mechanics, `openi2pd-tui` for
console presentation and `openi2pd-cryptography` for provider trust.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Keep the permanent
policy, including the several reconnaissance rule and the ban on local
compiler `-fsyntax-only`, in every delegation.

## Inspect first

- `applications/{PlatformCapabilities,LocalSocket,PrivateStorage,ConsoleRuntime,CredentialStore,RouteGuard}.*`.
- `mail/`, `irc/`, `tui/Terminal*`, `tui/TuiClient*`, `daemon/TuiServerWin32.cpp`.
- `build/CMakeLists.txt`, `tests/CMakeLists.txt`, `docs/platforms/`,
  `docs/experimental/`, `docs/user-guide/{mail,irc}/`.
- The `openi2pd-linux-windows` platform matrix and the current
  tracking/validation registers.

## Reference sources

- [Windows optional applications](references/windows-optional-applications.md)
  — shared adapters, provider limits and validation expectations.
- [Experimental platforms](references/experimental-platforms.md)
  — ReactOS capability rules, FreeDOS blockers and remote-backend boundary.
- [`../../../docs/platforms/compatibility.md`](../../../docs/platforms/compatibility.md)
  — component status vocabulary and current claims.
- [`../../../docs/architecture/platform-capabilities.md`](../../../docs/architecture/platform-capabilities.md)
  — ownership and fail-closed rules.
- [`../../../docs/design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints`](../../../docs/design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints)
  and [`../../../docs/experimental/freedos-remote-client.md`](../../../docs/experimental/freedos-remote-client.md)
  — ASCII-only experimental identity constraints.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md). Use
several read-only investigation subagents. Local compiler `-fsyntax-only` is
prohibited; no local builds, tests, scripts, validators, generators or
emulators are run from this skill.
Ask for:

1. the exact platform API, capability probe and failure path;
2. cleanup of every handle, descriptor, file stage and temporary path;
3. provider/runtime linkage and licence closure;
4. path encoding (UTF-8/UTF-16) and ACL/mode ownership;
5. capability-matrix vocabulary and documentation/tracking consistency;
6. tests prepared for manual CI, not run locally.

## Parallel implementation

- Keep shared adapters in `applications/` with one coordinator owner; do not
  let two writers edit `build/CMakeLists.txt`, `tests/CMakeLists.txt` or shared
  tracking concurrently.
- Windows mail/IRC/OTR/OpenPGP files are separate from protocol-only portable
  code. Do not add Windows-only behavior to `irc/Session.cpp` or `mail/Mail.h`.
- Keep experimental ReactOS/FreeDOS documentation and opt-in gates isolated
  from the Windows 10+ release path and from release workflows.
- Update skill references and tracking only after the implementation diff is
  reviewed; report proposed tracking rows to the coordinator.

## Conventions

- Capability status uses only `NOT_EVALUATED`, `PLANNED`, `PARTIAL`,
  `IMPLEMENTED`, `STATICALLY_REVIEWED`, `EXPERIMENTAL_UNTESTED`,
  `REMOTE_BACKEND_REQUIRED`, `BLOCKED_BY_PLATFORM`,
  `BLOCKED_BY_SECURITY`, `NOT_APPLICABLE`.
- Windows private roots require a fixed local drive, pinned non-reparse
  ancestors, a protected directory DACL owned by the current user and
  limited to that user and SYSTEM (existing protected directories may also
  include built-in Administrators), persistent ACLs and rejection of device
  names/UNC paths. Created files use protected user/SYSTEM ACLs; replacement
  is handle-based and atomic.
- Never log credentials, private keys, provider diagnostics or raw paths from
  untrusted input. Clear fixed buffers before release.
- Do not make an external executable a mandatory dependency when a maintained
  in-tree/library integration exists; do not invent cryptography.
- Local TUI/application IPC is never exposed over TCP. Remote backends need an
  existing authenticated/TLS protocol and explicit trust documentation.
- Keep C++23 for the core; a separate experimental client may use another
  language standard only with a documented exception and no core reduction.

## Known issues and decisions

- Experimental visual identity (2027-01-01, static): ReactOS and FreeDOS have
  no release artwork, installer icons, theme mockups or validated visual
  adaptation. Any future FreeDOS remote front end is plain-text ASCII only
  (`OpenI2Pd` live-text identity, optional
  `assets/branding/terminal/compact-ascii.txt`) with 80×25 monochrome fallback
  and no Unicode/ANSI/truecolor/bitmap/mouse requirement; keep stored gateway
  UTF-8 separate from ASCII display. Current visible labels and documentation
  use exact `OpenI2Pd`; technical executable/service/path/ID names and
  existing `OpenI2Pd` identifiers remain unchanged; never global-replace
  lowercase `openi2pd`; historical records retain original spelling; supplied
  vector wordmark/logo artwork and `logo-original.png` remain unchanged
  (SVG accessible titles and terminal live-text marks use `OpenI2Pd`). Do not
  present experimental identity as supported or validated.

- Windows desktop router session end is owned by `Win32/Win32App.*` and the
  router entry point, not optional `mail`/`irc` clients: `WM_QUERYENDSESSION`
  allows the query, only committed `WM_ENDSESSION` requests one close and
  immediate stop, and the entry point runs the single ordered `Daemon.stop()`.
  `DesktopSessionEnd` is checked statically by `test-win32-shutdown-deadline`;
  Windows logoff/shutdown runtime validation remains pending.

- Windows optional OpenPGP must use `std::condition_variable_any` for a
  stop-token `wait_for`; `std::condition_variable` lacks that overload.
  Ordinary Windows CI does not compile optional mail/IRC/provider targets;
  keep a dedicated authorized compile lane and inspect its first-party
  diagnostics. Verify MSYS2 `tmpfile` deprecation annotations and extended
  `FileRenameInfo` behavior on the real toolchain before claiming clean
  builds.

- Windows TUI named pipe serves a bounded pool (eight) of concurrent clients;
  the first live instance keeps `FILE_FLAG_FIRST_PIPE_INSTANCE` squatter
  protection. Do not widen the pipe DACL to make service-account access pass.
- Windows OpenPGP currently runs GPGME inside the standalone mail process,
  pending a reviewed helper-process isolation lane. Do not describe it as
  POSIX helper parity.
- OTR on Windows requires a dynamic same-toolchain libotr/libgcrypt provider
  with matching UCRT runtime. The current CMake discovery does not inspect
  import-table linkage or CRT family, so the packager must verify that
  requirement; static provider linking and mixed CRT families are unsupported
  and must not ship. No provider means protected sends are unavailable.
- ReactOS uses the Windows backend plus runtime capability probes and fails
  closed. FreeDOS is blocked; `I2PD_EXPERIMENTAL_FREEDOS=ON` and
  `I2PD_REMOTE_CLIENT_ONLY=ON` currently fail closed with a concrete reason.
- Credential adapters (DPAPI CurrentUser and Windows Credential Manager) are
  explicit local helpers; mail and IRC do not automatically persist passwords.

## Do not

- Do not weaken pipe DACLs, peer checks, private-file ACLs, reparse checks,
  route admission or provider fail-closed behavior for compatibility.
- Do not add PDCurses/legacy console fallbacks to Windows or expose local IPC
  to a network.
- Do not add ReactOS/FreeDOS to release matrices, workflows, artifacts or
  supported-platform claims without separate authorization and evidence.
- Do not claim `STATICALLY_REVIEWED` is runtime validation.
- Do not run builds, tests, scripts, validators, generators or emulators
  locally; use manual CI only after supervisor authorization.

## Prepare for CI

Prepare focused manual Windows lanes for CMake configure with
`I2PD_BUILD_MAIL=ON`, `I2PD_BUILD_IRC=ON`, `I2PD_WITH_OTR=ON`/provider package
selection and `I2PD_WITH_OPENPGP=ON`; run `test-application-platform`,
`test-tui-win32-pipe`, `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`,
`test-irc-protocol`, `test-irc-session`, `test-irc-workspace`,
`test-irc-tunnel` and provider fixtures on an exact revision. Run Windows Unicode path/console/ACL/reparse negative checks and a
separate Windows OTR provider DLL/licence check. Do not add experimental
ReactOS/FreeDOS workflows.

## Tracking

Record changed paths, decisions, remaining blockers and exact pending manual
validations in `.agents/tracking/TASKS.md`, `WORKSTREAMS.md`, `TODO.md`,
`PROGRESS.md`, `PENDING-VALIDATIONS.md`, `BLOCKERS.md` and `CONTINUATION.md`.
Keep `openi2pd-linux-windows`, `openi2pd-tui`, `openi2pd-build`,
`openi2pd-cryptography`, `openi2pd-packaging` and `openi2pd-privsep` links
consistent with this skill.

## References

- [Windows optional applications](references/windows-optional-applications.md)
- [Experimental platforms](references/experimental-platforms.md)
- [`../../../docs/platforms/`](../../../docs/platforms/)
- [`../../../docs/experimental/`](../../../docs/experimental/)
