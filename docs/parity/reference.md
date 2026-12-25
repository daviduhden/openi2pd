<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity reference.
-->

# Reference identity and comparison rules

## Verified Java reference

| Field | Value |
|---|---|
| Release | `i2p-2.14.1` |
| Annotated tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |
| Peeled commit | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Commit date | 2026-11-04T11:20:56-05:00 |
| Release publication | 2026-11-06T00:19:24Z (GitHub release API) |
| Published I2P API/netdb version | `0.9.71` (`CoreVersion.PUBLISHED_VERSION`) |
| Current native worktree wire version | `0.9.71` (`libi2pd/version.h`; network ID 2, product 4.1.0 and release tag unchanged; current worktree IPC protocol 8 versus historical 4.1.0 protocol 6) |
| Primary source | `https://i2pgit.org/I2P_Developers/i2p.i2p.git` / `https://github.com/i2p/i2p.i2p` |
| Local read-only clone | `/tmp/opencode/i2p-java-2.14.1` |
| Future/reference-only review | Java master `c594169` and `c594169..9b12ffe` were inspected read-only for future/experimental updates (including reseed trust anchors/default sources and the 9b12ffe non-floodfill RouterInfo reply gate, PROP-2070); Java master is not the stable comparison target and is not vendored, built or dynamically tested. |

The local clone is shallow at the tag commit and is used for source
inspection only. It is not built, modified or added to the repository.
The Android application is referenced externally by Java and is not part
of this source tree; see `FEAT-0317`. The historical published 4.1.0
release used I2P wire version `0.9.70`; the current parity worktree
advances `I2P_VERSION` to `0.9.71` to match Java 2.14.1's published
netdb/API version. This is an uncommitted static change with no new
release or tag, and the network ID remains 2.

## Historical references

Earlier audits used Java 2.13.0 (`9134f808337b401e8e53c73734c81fab04280c9d`)
and Java 2.14.0 (peeled commit `9702ba83...`). Their records remain
historical evidence in `docs/FEATURE-PARITY.md` and interop fixtures;
they are not the current comparison target.

## Upstream i2pd reference

The fork also reviews `PurpleI2P/i2pd` branch `openssl`. The latest
documented reviewed range is
`af5ec421baad000ac53c080e4f651529c3c81f05..faa91061690f7f404bc018d1d5c02379f6a3b83f`
(see [upstream-sync.md](../upstream-sync.md)); `e44dd08` (decaying peer
transfer rates) was adopted statically with actual-length accounting,
`528eb669` was already implemented locally, and the remaining commits
are classified as merge-only, equivalent or inapplicable without
merging or cherry-picking them. Earlier `3919a967`, `af5ec421` and
`711b026c` continuations remain recorded historical review evidence.

## Comparison rules

- Compare observable behavior, wire formats, persisted formats, CLI/TUI/
  Android/admin surfaces and failure modes, not class layout.
- Preserve deliberate openi2pd improvements (native multiprocess IPC,
  OpenBSD pledge/unveil, Linux/Windows/Android isolation, C++23 core,
  explicit typed administration, no web console, no JVM dependency).
- A Java behavior is not copied if it contradicts an openi2pd security
  invariant; record the decision in `exceptions.md`.
- Reference-derived tests must use isolated topologies and pinned
  revisions in manual CI only.
- Internal Java-only facilities (in-JVM classes, bundled HTTP client,
  JNI GMP acceleration) are classified `ARCHITECTURE_SPECIFIC` rather
  than treated as missing user features.
