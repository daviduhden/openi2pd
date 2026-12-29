<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Upstream sources and maintenance

The router incorporates selected changes from PurpleI2P. The latest
recorded review of the `openssl` branch reaches
`27b219d8572f67720a93ba56717786ff85773ae9`. Reviewed commits may
already have equivalents here or depend on the upstream web console.

For each update, record the old and new revisions, compare the affected
consumers and preserve local build, security and translation changes.
Check protocol compatibility separately against the
[Java reference](parity/reference.md).

## Imported sources

| Project | URL | Branch | Commit | Imported into |
|---|---|---|---|---|
| Documentation | https://github.com/PurpleI2P/i2pd_docs_en | default (`master`) | `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e` | `docs/` (upstream files; fork reports coexist) |
| Tools | https://github.com/PurpleI2P/i2pd-tools | default (`master`) | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | `tools/` |

## Imported-file rules

- Upstream license and copyright notices are preserved:
  `docs/LICENSE`, `docs/about/license.md`,
  `tools/LICENSE`, and copyright headers in source files.
- Tool provenance, imported/local-only files and per-executable coverage are
  recorded in `docs/tools/provenance.md`; `tests/check-tools-inventory.cmake`
  checks the manifest and source inventory.
- Documentation provenance is split into three explicit inventories:
  `contrib/upstream/docs-files.txt` (upstream paths),
  `contrib/upstream/docs-path-map.txt` (renamed upstream paths) and
  `contrib/upstream/docs-extra-files.txt` (LICENSE/README/MkDocs). Fork-owned
  pages are not copied from upstream and must not be added to these manifests.
- The upstream `mkdocs.yml` was adapted to `docs_dir: .`, the fork name and the
  integrated navigation; MkDocs is optional for publishing static docs and is
  not a daemon, build or runtime dependency. It is not invoked by CMake, the
  router, the TUI or any test that the daemon needs to run.
- `tools/Makefile`, `tools/CMakeLists.txt`, `dependencies.sh`,
  `.gitmodules` and the `i2pd` submodule directory were **not** imported.
  `tools/CMakeLists.txt` is a new in-tree build definition.

## December 29, 2026 source review

[Compare the 21 commits since a45a00000](https://github.com/PurpleI2P/i2pd/compare/a45a00000d22be160018bb94393f0770a806f09c...27b219d8572f67720a93ba56717786ff85773ae9).
Merge commits share the disposition of their change. This boundary records
source inspection only.

| Commits | Disposition | Local decision |
|---|---|---|
| 328104c57, b69be845a, f973a562a | Already implemented | Docker entrypoint guards existing paths and dangling certificate links. |
| fc31300d1 | Already implemented | Explore checks each connected floodfill independently. |
| 10833e5f9 | Adapted in 25e8c451 | Copy direct permission into each deferred netDb referral. A connected parent cannot grant it. |
| 740c15b6c, 1eba79915 | Incompatible as written | ClientContext keeps global proxies alive across tunnel reload. |
| b98b7e6d6 | Incompatible as written | Immediate disconnect on lost interest would affect comment and PEX peers. Retain seed inactivity policy. |
| 4d6eaeee1, 73daff950 | Already implemented | Torrent file-end ranges bound padding. Block status and epoch precede reservation. |
| be283ccc8 | Partial | XP is outside the Windows target. Review Unicode path round trips separately on supported Windows. |
| 4c2be0c89 | Already implemented | GetInfo returns a const reference. |
| a8f386189, 75468fe6e | Already implemented | Streaming retains the owning pointer across packet handling. |
| b8abc5a59 | Adapted in 0d4c1de9 | Heapify eligible pieces. Keep fallback candidates when block leases fail. No performance measurements yet. |
| 91a0e6e06 | Already implemented | Streaming caps pending stream IDs before SYN. |
| 15ded2a63 | Already implemented for authorized writers | OpenBSDSandbox includes fattr in writer profiles. Keep network-only restrictions. |
| 9117bfeef, f2e7bf5cc | Already implemented | RouterInfo atomic writes and profile artifact writes check errors. |
| b2c629344, 27b219d85 | Already implemented | DeleteStream by ID locks the stream map and posts closure with an owning reference. |
