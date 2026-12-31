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

Use this skill for a bounded upstream review, adapting behavior to the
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

- [Public source guide](../../../docs/upstream-sync.md) — source pins,
  rules and user-visible effects.
- [Reference versions](../../context/REFERENCES.md) — stable Java release,
  source provenance and historical fixture boundaries.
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
- Keep documentation and tools pins distinct: the documentation comparison
  pin may advance after read-only GitHub verification, while the tools pin
  must match `docs/tools/provenance.md` and the imported `tools/` snapshot
  until all manifests and provenance are refreshed together.
- When porting copied tunnel-guide examples, keep `signaturetype` spelling,
  comments on their own lines (everything after `=` is part of the value),
  I2P base64 PSKs (`-`/`~`) and accurate HTTP proxy examples; follow
  `docs/upstream-sync.md` and record verified tips in
  `.agents/audits/upstream-sync.md`.

## Reconstruct the review window

- Read the latest boundary and corrections in the
  [ledger](../../audits/upstream-sync.md). The 213 numbered rows are initial
  assessments. Later dispositions supersede them without erasing the original
  rationale. Inspect the present code, tests and consumers again before
  picking up an older proposal.
- Resolve `PurpleI2P/i2pd:openssl` through read-only GitHub access. Compare
  immutable endpoints, include all parents and account for every SHA, even
  when the change entered the branch months after its author date. Follow
  [the comparison checklist](references/sync-checklist.md) for pagination,
  UTC boundaries and independent merge changes.
- Keep the peeled Java release commit, distinct Java master findings and
  PurpleI2P's development branch in separate records. Verify the current
  release and its annotated tag against the reference register. Require
  evidence for both directions before changing an interoperability claim.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main).
Keep upstream branch names and release tags as read-only comparison
inputs. Check the fork's main commit and its own vX.Y.Z namespace
independently. Never derive the product version from git describe or an
upstream tag.

## Compare the current consumers

- Read the entire dependency chain and the final constant values. A later
  change can remove the need for an intermediate correction. Peer rates
  now decay over monotonic time and count actual block lengths. The old
  2500 ms sampling window and the upstream INI magnet path are historical.
- For a shared setting, compare the raw value, its effective default and
  its limit at every consumer. An unset tag window must survive datagram
  destination creation. A temporary override can affect other callers.
- For piece scheduling, check highest priority, current piece, rarity,
  applied progress, random ties and credit fallback separately. A scratch
  claim or a live lease is insufficient evidence of progress. Count a
  requested block once across duplicate holders. Exercise the last release,
  accepted receipt, stale epoch and checksum failure in the owning fixtures.
- Check both senders and receivers before narrowing a type filter. A
  DeliveryStatus acknowledgment may reach the tunnel gateway inside a
  Garlic message. Keep local nested dispatch and tunnel forwarding separate.
- On storage changes trace startup, cache inspection and removal through
  both direct and worker-backed paths. An incomplete directory inventory
  must never trigger reseeding or partial expiry. Distinguish an absent
  leaf from a failed deletion. Keep path conversion error handling outside
  visitor calls and omit paths, identities and exception text from logs.
  Compare the system call actually used with the role's OpenBSD promises.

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
- Clear the borrowed `Packet::from` before retaining a reordered streaming
  packet. Review ownership transfer, acknowledgment timers, retransmission
  and release on cancellation against the streaming ownership fixtures.
- Keep duplicate connection replacement separate from owner-checked removal.
  The removal guard protects a successor. Replacing an active peer still
  needs an explicit inactivity policy.
- No upstream change is validated until the corresponding manual CI lane and
  provenance/vectors are updated.

## Known issues and decisions

- Keep upstream synchronization changes scoped to reviewed commits and
  consumers. Record omitted or adapted changes in the internal ledger with
  their rationale instead of copying unreviewed upstream code.
- OpenSSL branch availability and Boost feature gates are version-specific;
  verify the local supported floors before adopting newer upstream APIs.
- Do not update the Java reference pin without checking the official stable
  release and preserving the previous provenance row.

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

Use the active ID in the [cumulative register](../../tracking/TASKS.md).
Keep earlier `UPSTREAM-*` records as history. Record exact SHA ranges, per-commit
decisions, consumers, prepared tests, omitted changes and outstanding evidence
in the internal ledger. Keep internal task IDs out of public guides.
Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Upstream synchronization checklist](references/sync-checklist.md)
- [Upstream sync policy](../../../docs/upstream-sync.md)
- [Attribution audit](../../../docs/attribution-audit.md)
- [Global policy](../../../AGENTS.md)
