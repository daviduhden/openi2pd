<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Agent Skills index.

Lists the project's reusable, task-specific agent procedures.
-->

# openi2pd Agent Skills

Start with [the internal reading order](../README.md) for task recovery.
Use the [maintenance procedure](../workflows/MAINTENANCE.md) when changing a skill.

This directory contains reusable Agent Skills in the open
`<name>/SKILL.md` layout. Each frontmatter declares a unique `name` and a
`description` that tells an agent when to load it. The canonical permanent
policy remains [`../../AGENTS.md`](../../AGENTS.md); skills add procedures and
file maps, not a second policy layer. Every skill has a `Maintenance &
Continuous Learning` section that applies this policy after task changes.

## Selection

For every implementation change with delegated, parallel or multi-step work,
the permanent policy requires several read-only reconnaissance subagents;
also load `openi2pd-agent-coordination` for the operational procedures and
scenario checklist that implement the active-prompt policy in `AGENTS.md`.

Load the smallest set that covers the change:

1. Start with the subsystem skill (`openi2pd-torrent`, `openi2pd-tui`,
   `openi2pd-android`, `openi2pd-tooling` for `tools/**`/Perl,
   `openi2pd-privsep` for supervisor/worker framing,
   `openi2pd-openbsd`/`openi2pd-linux-windows` for the platform adapter,
   `openi2pd-portability` for optional Windows applications or experimental
   ReactOS/FreeDOS boundaries, and the brand/design/icon/terminal skills for
   visual surfaces).
2. Add `openi2pd-cpp23` for native ownership/API changes.
3. Add `openi2pd-memory-security` when the change parses untrusted input,
   changes concurrency/lifetime, or needs a security review.
4. Add `openi2pd-i2p-interop` and/or `openi2pd-cryptography` when a wire
   format, identity, signature, ratchet, transport or Java parity claim is
   involved.
5. Add `openi2pd-build`, `openi2pd-packaging`, `openi2pd-ci`,
   `openi2pd-documentation`, `openi2pd-release` or `openi2pd-i18n` only when
   the change crosses those boundaries. UI strings always use
   `openi2pd-i18n`.
6. Use `openi2pd-upstream` for selective synchronization, not for ordinary
   development.
7. Use `openi2pd-release` for version metadata, release validation, tags,
   artifacts, checksums and publication. The coordinator owns all Git/tag
   and GitHub Release operations only under explicit authorization in the
   active prompt for that specific operation; authorization does not carry
   over and subagents never perform them.
8. Add `openi2pd-branding`, `openi2pd-design-system`,
   `openi2pd-iconography`, `openi2pd-android-material-expressive` and/or
   `openi2pd-terminal-design` for visual identity, tokens/themes, icon
   families, Android Material 3 Expressive appearance/store work and terminal
   presentation rules. Documentation-only edits still use
   `openi2pd-documentation`; Android Material work combines the Android and
   Material skills, and terminal presentation combines TUI and terminal-design.

Do not load all skills for every task. Combine them when a change crosses
subsystems, but keep one owner per file. Shared interfaces (`Log.h`,
`RouterContext`, CMake, `tests/CMakeLists.txt`, `TuiProtocol.h`,
`privsep/Protocol.h`, `privsep/TorrentStorage.*`, `privsep/DataStorage.h`,
`libi2pd_client/ClientContext.h`, `libi2pd_client/I2CP.h`,
`libi2pd_client/Torrents.h`, `libi2pd_client/TorrentsState.h`,
`libi2pd_client/TorrentsTunnel.h`, `libi2pd_client/SAM.h`, `libi2pd/Reseed.h`,
`daemon/Daemon.*`,
`daemon/UnixDaemon.cpp`, the Android JNI CMake graph and SAF AIDL) require
coordinator review. `openi2pd-build` owns CMake-side test registration;
`openi2pd-ci` owns workflow wiring and label-gate verification. For
`docs/security/ipc-protocol.md` version/type changes, `openi2pd-privsep` drafts
and TUI/OpenBSD/Linux/Windows owners review; `TuiProtocol.h` changes are drafted
by `openi2pd-tui`.

## Inventory

| Skill | Use for | Primary scope |
|---|---|---|
| `openi2pd-agent-coordination` | Single-prompt sequencing, parallel subagents, file ownership, task registry, synchronization barriers and context recovery | Agent execution and coordination procedures |
| `openi2pd-cpp23` | C++23 refactors, OOP, Modern.h, RAII, spans, expected, owned lifetimes | `libi2pd/`, `libi2pd_client/` |
| `openi2pd-memory-security` | Parser bounds, concurrency, lifetime and security audits | Protocol/crypto/client parsers |
| `openi2pd-i2p-interop` | Java 2.14.1 comparison target; historical 2.14.0/2.13.0 evidence | Transports, netDb, client protocols |
| `openi2pd-cryptography` | Primitives, signatures, ratchets, PQ and reseed trust | Crypto/identity/reseed |
| `openi2pd-privsep` | Supervisor/worker architecture and capability boundaries | `privsep/`, daemon wiring |
| `openi2pd-openbsd` | pledge/unveil, LibreSSL, imsg and OpenBSD service paths | OpenBSD-specific code |
| `openi2pd-linux-windows` | Linux sandbox and Windows IPC/process backends | Platform adapters |
| `openi2pd-torrent` | Native I2PSnark engine, DHT/PEX, storage and SAF | `Torrents*`, torrent docs/tests |
| `openi2pd-tui` | ncursesw/Win32 console and typed local administration | `tui/`, TUI IPC |
| `openi2pd-android` | Java 25, Material Views, JNI, service and SAF | `android/` |
| `openi2pd-build` | CMake, POSIX Make, dependencies and test registration | Build graph |
| `openi2pd-packaging` | Debian/Devuan/Ubuntu, Arch/Artix/Pacman, Fedora/Atomic, SELinux/AppArmor, Homebrew, static, reproducibility and compatibility/install layout | `debian/`, `contrib/`, `docs/packaging/`, `man/` |
| `openi2pd-portability` | Windows optional desktop applications, shared platform adapters, capability vocabulary and experimental ReactOS/FreeDOS boundaries | `applications/`, `docs/platforms/`, `docs/experimental/`, platform option gates |
| `openi2pd-tooling` | i2pd-tools, firewall generator and Perl utilities | `tools/`, Android/Perl helpers, interop checks |
| `openi2pd-upstream` | Selective upstream/i2pd-docs/i2pd-tools sync | Provenance and sync docs |
| `openi2pd-ci` | Manual workflows, CTest labels, sanitizers and `gh` triage | `.github/workflows/` |
| `openi2pd-release` | Version metadata, stable tags, release artifacts, checksums and publication | Release workflows/docs, `version.h`, artifacts |
| `openi2pd-documentation` | Docs, licensing, branding and tracking coherence | `docs/`, metadata |
| `openi2pd-i18n` | UI translations, locale selection, native/Android catalogs and parity tests | `i18n/`, `values-*`, TUI text |
| `openi2pd-branding` | Visual identity, logo/wordmark variants, canonical assets and docs mirror, README/social art and provenance | `assets/branding/`, `docs/branding/`, `docs/design/BRAND-GUIDELINES.md` |
| `openi2pd-design-system` | Canonical tokens, semantic color/theme roles, typography, spacing, shape, motion and state mappings | `docs/design/DESIGN-SYSTEM.md`, `docs/stylesheets/brand.css`, token exports |
| `openi2pd-iconography` | Icon families, 24×24 geometry, tinting, optional badges, platform icon mappings and icon accessibility | `assets/branding/icons/`, `docs/design/ICONOGRAPHY.md`, derived icons |
| `openi2pd-android-material-expressive` | Android Material 3 Expressive roles, adaptive/monochrome icons, notifications/tiles/shortcuts/About, appearance/store hygiene | Android resources, `docs/android-modernization.md`, Fastlane metadata |
| `openi2pd-terminal-design` | Terminal identity, TUI theme roles, `NO_COLOR`/depth fallback, monochrome cues, ASCII/Unicode text marks and experimental ASCII rules | `tui/Theme.h`, terminal adapters, `assets/branding/terminal/` |

## Working contract

Resume [cumulative tasks](../tracking/TASKS.md) and check the current
handoff before assigning files. Keep independent work in parallel inside
the active program. Update the owning skill after reviewing actual consumers.
The [coordination rules](../workflows/SUBAGENT-COORDINATION.md) distinguish
recovered work from independent prompts waiting in a queue.

- Read [`AGENTS.md`](../../AGENTS.md), including `## Mandatory operating
  policy` and the
  [permanent autonomous development policy](../../AGENTS.md#permanent-autonomous-development-policy),
  the selected `SKILL.md` and only the referenced material needed for the
  task. Consult `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/tracking/PROGRESS.md`, applicable
  compatibility matrices/registers, current `git status`/`git diff` and
  relevant historical GitHub Actions results (read-only `gh`) before editing.
- Follow the strict active-prompt coordination and mandatory synchronization
  policy in `AGENTS.md`: process one independent user prompt at a time, launch
  several read-only investigation subagents before every implementation change
  including small edits, distribute independent implementation units, keep
  explicit disjoint write scopes, and do not finalize while delegated or
  internal work is active. If subagents are unavailable, report the
  limitation and continue authorized static work directly without
  abandoning pending tasks. Load `openi2pd-agent-coordination` for the
  operational procedure.
- Implement justified in-scope fixes, hardening, parity improvements and
  prepared regressions directly instead of stopping at a report or proposal
  unless the task is explicitly read-only. Search the repository for
  equivalent patterns whenever a defect or warning is found.
- Every repository change performs the mandatory `Continuous Agent & Skills
  Maintenance` procedure in `AGENTS.md`, updates affected instructions or
  skills with substantive reusable knowledge, and keeps tracking documents and
  compatibility matrices coherent. The manual maintenance gate checks
  structure, changed paths and local references; semantic relevance remains an
  explicit review obligation.
- Never duplicate normative policy. Link the single `AGENTS.md` owner and keep
  only the subsystem procedure, file map, invariant or review step here. A
  rule change updates the owner and removes stale copies in the same
  increment; generated lists and values owned by another skill are not
  restated.
- Do not compile, configure a build, run CTest, Gradle, sanitizers, fuzzers,
  compiler `-fsyntax-only`, project scripts, validators or generators locally.
  Use only static analysis, source/documentation inspection, read-only Git and
  existing GitHub Actions results; prepare compile-free checks and focused
  regressions for manual-only CI. Inspect relevant historical GitHub Actions
  evidence read-only with `gh` before modifying related code; never dispatch,
  rerun, cancel, publish or mutate remote state without explicit authorization
  in the active prompt for that operation.
- Preserve C++23, Java 25, ncursesw, Material Design 3 Views, Perl, OpenBSD,
  LibreSSL, OpenSSL, privilege separation, native IPC and the official
  languages English, Spanish, Russian and Simplified Chinese (`zh-Hans`).
  Repository docs/comments/agent instructions remain technical US English;
  the coordinator's final user-facing report is Spanish. Never declare
  compatibility without sufficient evidence or weaken security for it.
- Git, worktree, commit, tag, push, publication and release rules are owned by
  `AGENTS.md` Hard rules and Stable releases; subagents never perform those
  operations, and only the coordinator may do so with explicit authorization
  for that specific operation in the active prompt using the configured Git
  identity. Never attribute authorship or co-authorship to an agent. Inspect
  `git status`/`git diff` and preserve existing worktree changes.
- Do not install dependencies or fetch/vendor code locally to enable a build,
  test or inspection; no hidden downloads. Preserve LICENSE/NOTICE/provenance
  and technical identifiers/paths unless an approved migration exists.
- Record code as implemented by static analysis separately from pending CI
  compilation, pending CI tests, functional equivalence and validated
  interoperability/CI states.
- Keep `.agents/tracking/TODO.md`, `ROADMAP.md` and `.agents/tracking/PROGRESS.md` coherent. Subagents report
  proposed tracking rows to the coordinator; the coordinator owns shared
  tracking-file edits.
- After changes to a skill, agent definition or this index, validate the
  complete inventory, required sections, cross-links and CI guard together.
  Do not use cosmetic rewrites to satisfy the synchronization requirement.

## Skill maintenance

Before considering a skill change complete:

1. Keep the directory name, `name` frontmatter, this inventory row and
   `tests/check-agent-skills.cmake` `expected_skills` in lockstep.
2. Use a single-line `description: Use when ...`; state the subsystem and its
   exclusion boundary.
3. Resolve every relative Markdown link from the containing file during
   review; `agent-skills-static` enforces `references/` link/orphan closure and
   the LICENSE header. Preserve the LICENSE reference.
4. Keep `## Reconnaissance`, `## Known issues and decisions`, `## Do not` and
   `## Tracking`; require several read-only investigation subagents, a link to
   `AGENTS.md#permanent-autonomous-development-policy`, explicit
   `-fsyntax-only`/script/validator limits, reusable decisions/pitfalls and
   coordinator-owned tracking edits.
5. Prepare `agent-skills-static`, `language-modernization-static` and other
   compile-free checks for manual-only GitHub Actions CI; do not execute
   project scripts, validators, checkers or compiler `-fsyntax-only` locally
   under the static-only policy. Dynamic validation remains manual CI work.
   Never claim a check passed unless it was executed there.
6. If a pinned policy phrase, seam name or required section changes, update
   `AGENTS.md`, the owning skill/reference, the technical doc and the checker in
   the same increment.
