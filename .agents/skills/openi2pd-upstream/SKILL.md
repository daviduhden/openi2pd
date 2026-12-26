---
name: openi2pd-upstream
description: Use when reviewing or applying selective upstream i2pd, i2pd-docs or i2pd-tools changes, updating provenance, synchronization manifests or documenting an omitted upstream change.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd upstream synchronization

## Activate when

Use this skill for a bounded upstream review, cherry-picking behavior into the
C++23/privsep/native-TUI architecture, updating provenance manifests or
recording why an upstream commit was omitted. It is not for ordinary feature
development.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The fork keeps its
C++23, privilege-separation, native TUI/Android, CMake and release identity;
upstream synchronization is selective.

## Inspect first

- The exact upstream repository, branch and commit range under review.
- [Disposition ledger](../../audits/upstream-sync.md). Record the range and
  decisions here. Publish only current source pins, import instructions
  and user-visible effects in the human guides.
- [`../../../docs/upstream-sync.md`](../../../docs/upstream-sync.md),
  [`../../../docs/UPSTREAM-README.md`](../../../docs/UPSTREAM-README.md) and
  [`../../../.agents/audits/files-changed.md`](../../../.agents/audits/files-changed.md).
- `contrib/upstream/sync.sh` and its path/file manifests; the script is for
  comparison/import workflow, not local execution by this skill.
- The local files that already implement the same behavior; avoid duplicating
  an earlier partial sync.
- License/provenance at
  [`../../../docs/attribution-audit.md`](../../../docs/attribution-audit.md).

## Reference sources

- [`../../../docs/upstream-sync.md`](../../../docs/upstream-sync.md) — imported
  sources, reviewed commits, rules and reproducible comparison.
- [`../../../docs/UPSTREAM-README.md`](../../../docs/UPSTREAM-README.md) —
  upstream documentation mapping.
- [`../../../contrib/upstream/sync.sh`](../../../contrib/upstream/sync.sh) and
  `contrib/upstream/*.txt` — manifests and path mapping.
- [`references/sync-checklist.md`](references/sync-checklist.md) — review and
  omission template.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. exact upstream commit/date/files and the behavior change;
2. whether the local tree already implements or rejects it;
3. architecture conflicts (C++20 fallback, browser console, GNU make, release
   metadata, vendored code, privilege assumptions);
4. required in-tree tests/docs/provenance updates;
5. license/provenance risk.

Do not let a subagent execute `sync.sh`, clone into the source tree, build or
run tests.

## Parallel implementation

- Split by independent upstream commit/behavior after the conflict analysis.
  Do not parallel-edit the same local file.
- One owner maintains the disposition table and omission rationale.
- The coordinator approves architecture-changing imports and any new
  dependency/license.
- Keep a single local commit-equivalent change set per behavior; do not replay
  unrelated upstream formatting.

## Conventions

- Review commits individually; do not import a branch wholesale.
- Preserve local C++23, CMake, native TUI/Android, privilege separation and
  release identity. Omit upstream browser-console, GNU make, vendored
  submodule/download and release-metadata changes unless a separate approved
  task says otherwise.
- Reimplement behavior independently when direct code import conflicts with
  license/provenance or architecture. Record the decision.
- Keep I2P wire/persisted formats compatible; add a specification reference and
  regression for any change.
- Update `.agents/audits/upstream-sync.md` with commit, date, disposition (applied,
  already present, adapted, omitted, deferred) and reason.
- Preserve upstream notices and first-party license headers; do not relicense
  imported files.

## Known issues and decisions

- The 213-commit table records initial dispositions. Consult the
  December 22 adaptation notes for the destination ring and benchmark
  network boundary tests before reapplying rows 001, 002, 005 or 006.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main).
Keep upstream branch names and release tags as read-only comparison
inputs. Check the fork's main commit and its own vX.Y.Z namespace
independently. Never derive the product version from git describe or an
upstream tag.

- Locate the latest audited SHA across the complete synchronization report,
  not its first historical section. Classify dependent fixes together: an
  averaging-formula correction is obsolete if that averaging was deferred;
  an upstream INI path fix does not apply to native bounded magnet storage.

- Read the actual interval constant when importing sampling changes: commit
  4f357490 describes 3.5 seconds but sets 2500 milliseconds. Preserve the
  final source semantics and review idle decay and unit-sensitive tests
  together; intermediate upstream intervals need not become local states.

- Adapt identity-cache fixes to the fork's key-loader classifier, not just
  upstream's exact transient marker. Review lookup and insertion for every
  endpoint type; matching only one permits unintended cross-section reuse.
  Treat a newly verified Java release as a separate reference until its
  source window and fixtures are reviewed; preserve historical pins.

- Review logging-only upstream changes for operand privacy as well as level.
  The duplicate torrent RPC warning uses a fixed outcome without its name;
  browser file-path diagnostics have no native-console equivalent. A merge
  carrying the same patch is provenance, not a second implementation.

- For authority-only bracketed IPv6 URLs, retain the closing-bracket index
  across the host parser branches and slice only the address inside it.
  A URL without a port or path must round-trip with exactly one bracket pair;
  cover both plain and credential-bearing authorities without logging them.
  Upstream's fix does not resolve query/fragment-only authority parsing, which
  needs a separate URI grammar review rather than an inferred behavior claim.

- The current Java comparison target is 2.14.1 (2.14.0 remains a historical fixture baseline); earlier 2.13.0 work is
  historical evidence. Upstream OpenSSL review windows use UTC timestamps,
  `%aI %cI`, and merge commits do not carry independent tree changes.
- Never use a moving `--since`/`--until` window that hides the pinned tip.
  Record removed/obsolete upstream changes explicitly instead of silently
  dropping them.
- Browser-console, obsolete GNU make and incompatible packaging changes remain
  intentionally omitted.
- Reviewed `openssl` windows and their exact high-water marks live in
  `.agents/audits/upstream-sync.md`. Resolve the branch again before claiming the last
  recorded mark is still the tip; preserve earlier window dispositions.
- Upstream torrent `cancel` replies are unconditional; keep the fork's
  `m_IsFast` gate. Upstream `Makefile.linux` and the Debian quilt series have no
  local target (CMake components and no GNU make), so their fixes are recorded
  as omitted rather than ported.
- Check optional Boost container optimizations against the exact declared
  floor before adapting them: `unordered_flat_map` needs the relevant newer
  Boost API, and `dynamic_bitset::find_first_off` is a Boost 1.90 facility.
  Do not raise the supported dependency floor for an optimization without a
  separately justified compatibility decision.
- Upstream OpenRC `command_args_background` assumes daemonizing command
  semantics. The local service uses foreground mode with `supervise-daemon`,
  and helper commands rely on `${name}`; assess both before porting init-file
  edits.
- Clearing `Packet::from` is required before retaining a reordered streaming
  packet: it is borrowed ratchet-session state, not packet-owned lifetime.
  The stream reorder queue currently lacks an isolated regression seam.
- No upstream change is validated until the corresponding manual CI lane and
  provenance/vectors are updated.

- A historical reviewed `openssl` window is
  `e485e138c713dff2ff81bfba112c086da3fe7793` through
  `2b92f2d487288304aafcf92d484ff322ec52e62b`. Datagram queue clearing, the
  120 s resume throttle and `piecesAvailable` are adapted; connection
  replacement is deferred pending identity-keyed removal; the intrusive
  receive queue and browser display commit are rejected. Keep
  `.agents/audits/upstream-sync.md`, TODO and the latest audited window together.
- Browser-console, legacy Makefile and Haiku changes remain incompatible with
  the fork. Never copy an upstream pooled-packet ownership change without
  proving the source owner is released.
- The 2026-12-25 read-only review observed Java master at `c594169` and
  `PurpleI2P/i2pd:openssl` at `faa9106` (after `711b026c`). Record those
  revisions separately from the pinned `i2p-2.14.1` target and historical
  windows; no import, merge, cherry-pick or dynamic upstream validation is
  claimed. The `e44dd08` decaying peer-rate change now uses actual block
  length, monotonic timestamps and overflow-safe helpers in `Torrents.h`
  rather than upstream's nominal block size. Put detailed per-commit
  dispositions in `.agents/audits/upstream-sync.md` and keep `.agents/tracking/TODO.md` synchronized
  through the coordinator.
- The 2026-12-26 follow-up reviewed `PurpleI2P/i2pd:openssl` through
  `a45a0000` (`7ef6f67f` pending NEXT_KEY 30-second replacement with
  validate-before-mutate timestamp clear, `a45a0000` non-floodfill cached
  floodfill RouterInfo reply) and Java master through `92abed93` (which
  matches `a45a0000`; `fc56ea57`/`506520df` already equivalent and
  `76f23415` not applicable). Keep these as future/hardening dispositions
  separate from the stable `i2p-2.14.1` target and record them in
  `.agents/audits/upstream-sync.md`.

## Do not

- Do not run `sync.sh`, clone/fetch into the tree, build, test, fuzz, run
  project scripts, validators or compiler `-fsyntax-only` locally. Prepare
  compile-free structural checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not merge an upstream branch, copy a whole directory or import code with
  unclear licensing.
- Do not reintroduce GNU make, the HTTP console, web assets, submodules or
  hidden downloads.
- Do not adopt upstream release/version metadata that conflicts with openi2pd
  identity.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Update static provenance/link checks and the relevant subsystem tests.
- Register focused regressions for each applied behavior; use the owning
  skill's labels.
- Check that documentation-link, branding and build-system-static checks still
  cover the changed manifests.
- Record upstream review as static until the manual CI build/tests pass. Do not
  attribute an upstream test result to the local tree.

## Tracking

Use `UPSTREAM-*` in `.agents/tracking/TODO.md` and the upstream sync document. Record the exact
commit range, disposition per commit, local files, tests and omitted changes.
Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Upstream synchronization checklist](references/sync-checklist.md)
- [Upstream sync policy](../../../docs/upstream-sync.md)
- [Attribution audit](../../../docs/attribution-audit.md)
- [Global policy](../../../AGENTS.md)
