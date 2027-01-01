<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: contributing.

Documents project documentation.

-->

Contributing
============

Coding guideline
----------------

1. Keep dependencies pointed toward the core.
   - Keep service and daemon headers out of `libi2pd/`.
   - Client services in `libi2pd_client/` can use the core. Keep daemon
     orchestration in `daemon/`.
   - Source lists are explicit in `build/CMakeLists.txt` and
     `tests/CMakeLists.txt`; the old `filelist.mk` is removed.
2. Use C++23. The supported compiler floors are GCC 13, Clang 17 and MSVC
   19.35 (VS 2022 17.5). There is no C++17/C++20 fallback.
3. Use existing abstractions.
   - Prefer an appropriate standard or Boost facility.
   - If a feature exists in both, prefer the standard library.
   - Keep the existing `std::expected` portability shim for OpenBSD libc++
     rather than replacing it with a project-specific error type.
4. Do not add a dependency without discussion. Boost, OpenSSL/LibreSSL and
   zlib are already part of the supported baseline; version floors are in
   [dependencies](../dependencies.md).
5. Follow the surrounding style. Use the repository's `.clang-format`
   for C++ and Java. Keep generated JNI headers intact. When reformatting
   Perl or shell, review literal fixtures and preserve executable bits.
6. When working with binary data, mind endianness. Use the facilities in
   `libi2pd/I2PEndian.h`; do not add compiler-specific byte-swap fallbacks.
7. Use CMake/Ninja or the POSIX make front-end. Do not add GNU make rules,
   submodules, configure-time downloads or a web console.

Security reporting
------------------

Do not report security vulnerabilities in public issues, pull requests, or
comments. Use [GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new)
and follow the [security policy](https://github.com/daviduhden/openi2pd/blob/main/.github/SECURITY.md).
The maintainer process is documented in
[vulnerability management](../security/vulnerability-management.md).
Report ordinary bugs through the public issue tracker.

Documentation and synchronization
---------------------------------

- Keep the fork guides in `docs/` coherent with the real code. The published
  entry point is the [Developer guide](../developer-guide/README.md); the
  upstream import and comparison procedure is
  [upstream-sync.md](../upstream-sync.md).
- Read the [brand guidelines](../design/BRAND-GUIDELINES.md),
  [design system](../design/DESIGN-SYSTEM.md),
  [iconography](../design/ICONOGRAPHY.md) and
  [rebranding audit](../REBRANDING.md) before changing branding, docs
  styling, icons, screenshots or packaging artwork. Keep canonical assets in
  `assets/branding/` and synchronize `docs/assets/branding/` with
  `tools/scripts/sync-branding-assets.sh`; do not redesign the mark, modify
  `logo-original.png`, add external icon fonts/tracking images or reuse stale
  upstream PurpleI2P screenshots as current OpenI2Pd UI.
- Run `perl tools/scripts/check-doc-links.pl docs`,
  `perl tools/scripts/check-doc-nav.pl` and
  `perl tools/scripts/validate-branding.pl` before sending a documentation
  change. Run the sync/renderer/generator helpers only in an authorized
  change environment; static-only agents do not execute them locally.
- Do not copy an upstream HTML page into `docs/`: convert it to Markdown,
  preserve headings, anchors, images, tables, code blocks and license text, and
  record the upstream commit in `docs/upstream-sync.md`.
- Do not overwrite fork-owned C++23, IPC, TUI, BitTorrent, Android, CMake, Perl
  or OpenBSD pages with a bulk upstream copy. Merge only corrections that still
  apply to this tree.
- MkDocs is optional publication tooling. The daemon and build must not depend
  on it.
- Maintainer procedures for versioning, releases, manual CI, reproducible
  builds and upstream synchronization are indexed in the
  [maintainer guide](../maintainers/README.md).
