<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Upstream synchronization, attribution and licensing

OpenI2Pd adapts selected changes from the PurpleI2P projects while
maintaining its own C++23 architecture, native interfaces and release
identity. The detailed upstream comparison and behavior matrix are in
[upstream sources and maintenance](../upstream-sync.md). This page describes
the maintenance process, licensing obligations and provenance boundaries.

## Upstream references and pins

| Project | Branch | Reviewed pin | Local use |
|---|---|---|---|
| [PurpleI2P/i2pd](https://github.com/PurpleI2P/i2pd) | `openssl` | `2b9d7aec32d0db5d69321db43e1a155d03f56479` | Selected native router, protocol, torrent and hardening changes. |
| [PurpleI2P/i2pd_docs_en](https://github.com/PurpleI2P/i2pd_docs_en) | `master` | `3b734b1cc364ff6972fa37fa28c109ce773e81dd` | Documentation baseline plus fork edits and manually ported example fixes. |
| [PurpleI2P/i2pd-tools](https://github.com/PurpleI2P/i2pd-tools) | `master` | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | Imported tools; rewritten for C++23 and the fork build. |

The documentation comparison pin in `contrib/upstream/sync.sh` follows the
reviewed documentation tip. `sync.sh --docs` reports remaining upstream file
diffs for manual review. The tools import, comparison pin and
[tool provenance](../tools/provenance.md) remain at the reviewed snapshot
until newer tool changes and import manifests are reviewed. The newer
upstream tool tip is not imported merely because it exists.

## Import and review process

1. Compare the current pin with the upstream target revision, including
   changes to behavior, configuration examples, dependencies and license
   terms. The Java interoperability target is tracked separately in the
   [reference matrix](../compatibility/java-i2p.md); do not confuse it with the
   upstream C++ source pin.
2. Port selected changes into the fork's C++23 structure, typed IPC and
   native interfaces. Do not bulk-copy upstream pages or source over
   fork-owned implementations such as CMake, IPC, TUI, BitTorrent, Android,
   Perl or OpenBSD code. Review equivalent paths and add focused regression
   or contract coverage where the change is testable.
3. For documentation imports, record upstream paths in
   `contrib/upstream/docs-files.txt`, renamed paths in
   `contrib/upstream/docs-path-map.txt`, and license/README/MkDocs additions
   in `contrib/upstream/docs-extra-files.txt`. Keep locally authored pages
   outside the import manifests, preserve `docs/mkdocs.yml` navigation and
   convert HTML to Markdown while preserving headings, anchors, images,
   tables, code blocks and license text.
4. For tools, compare each file with the [tool inventory](../tools/provenance.md)
   and `contrib/upstream/tools-files.txt`. The fork supplies its own
   `tools/CMakeLists.txt` and links in-tree libraries.
5. Review example configuration, service units, packages and translated
   guides against the current parser and platform behavior. Record the
   reviewed upstream commit in [upstream-sync.md](../upstream-sync.md) and
   update any pin, manifest or provenance file together.
6. Validate the changed tree through the manual workflows described in
   [continuous integration](continuous-integration.md). Upstream comparisons
   and source review are not runtime evidence.

## Attribution, notices and licensing

- Preserve `LICENSE`, `NOTICE`, `docs/LICENSE`, `tools/LICENSE`, third-party
  module licenses, SPDX/legal notices and required copyright headers.
  Imported components retain their own notices; the short repository
  `LICENSE` pointer is not a relicense.
- Historical packaging attribution (`debian/changelog`, `contrib/rpm` changelog
  entries, `ChangeLog`) is retained as provenance and is not rewritten as
  current maintainer metadata. `debian/copyright` lists copyright holders for
  files that remain in the package.
- Personal author lines and non-essential individual credits were removed
  from functional files and current metadata in the
  [attribution audit](../attribution-audit.md). Do not remove legal notices,
  upstream repository references required for synchronization, or protocol
  data that happens to contain a name.
- The supplied branding artwork and its notices are documented in the
  [branding guide](../branding/README.md) and [asset inventory](../branding/assets.md).
  `tools/LICENSE` has an empty copyright holder field upstream; do not invent
  a holder or replace the license text.
- Packagers must install `NOTICE` and the relevant license files with
  documentation and package metadata. Preserve upstream URLs needed for
  license compliance and future synchronization.

## Public provenance and internal records

Public documentation records technical provenance: upstream repositories,
branches, reviewed commits, renamed paths, licenses and behavior differences.
Internal task, audit and validation identifiers used during maintainer review
belong in repository maintainer records, not in public user or maintainer
guides. When a public page needs to mention a review, describe the reviewed
revision and technical outcome rather than a private session or work log.
