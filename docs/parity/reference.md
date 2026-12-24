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
| Primary source | `https://i2pgit.org/I2P_Developers/i2p.i2p.git` / `https://github.com/i2p/i2p.i2p` |
| Local read-only clone | `/tmp/opencode/i2p-java-2.14.1` |

The local clone is shallow at the tag commit and is used for source
inspection only. It is not built, modified or added to the repository.
The Android application is referenced externally by Java and is not part
of this source tree; see `FEAT-0317`.

## Historical references

Earlier audits used Java 2.13.0 (`9134f808337b401e8e53c73734c81fab04280c9d`)
and Java 2.14.0 (peeled commit `9702ba83...`). Their records remain
historical evidence in `docs/FEATURE-PARITY.md` and interop fixtures;
they are not the current comparison target.

## Upstream i2pd reference

The fork also reviews `PurpleI2P/i2pd` branch `openssl`. The latest
documented reviewed tip is `fbae70efb8257a52140f6435b2520b9257696d35`
(see [upstream-sync.md](../upstream-sync.md)). On 2026-12-24 the remote
tip was `3919a967b8242556067ba30414aa8cb35d7a6873`; those newer commits
still need per-commit classification and must not be presented as
reviewed.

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
