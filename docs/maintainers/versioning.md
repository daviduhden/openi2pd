<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Versioning

## Product version

The product version is defined in `libi2pd/version.h`. CMake, Android,
Windows resources, man pages, packaging metadata and tools derive their
version strings from that definition. Keep the following aligned for an
intentional release change:

- `libi2pd/version.h`, the top `CHANGELOG.md` entry and the `ChangeLog`
  entry;
- `RELEASE.md` and `docs/releases/<version>.md`, kept synchronized in
  content with location-specific links;
- Android `versionName` and `versionCode` in the Gradle configuration;
- package recipes, Windows metadata and generated documentation references;
- the supported-version table in `.github/SECURITY.md` and the root
  `SECURITY.md`.

The current published stable release is 4.3.0, signed annotated tag `v4.3.0`
(object `f10597a4aa577bb576b607ceaa308306e1ce0616`) on commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`, recorded in
[the 4.3.0 release notes](../releases/4.3.0.md). The next maintenance
release, 4.3.1, is in preparation; no `v4.3.1` tag, published asset,
checksum or fresh exact-SHA validation result exists yet, as recorded in
[the pending 4.3.1 release notes](../releases/4.3.1.md). The previous release
was 4.2.0, recorded in [the 4.2.0 release notes](../releases/4.2.0.md). A
version string in `version.h`, a changelog entry or a readiness page is not a
published release. Name a version as stable, supported or fixed only when the
matching immutable tag and verified assets exist, or when the fix is on
`main` as described by the security policy. Keep future candidate changelog
headings and release notes explicitly pending publication until a tag and
verified assets exist; static validators, prepared tests and source review do
not establish runtime, visual or device validation.

## Independent version contracts

These values change only when their own contract changes; do not derive one
from the product version:

| Contract | Current value | Notes |
|---|---|---|
| I2P wire version | 0.9.71 on network 2 | RouterInfo and network compatibility; compare against the pinned Java target. |
| Internal worker IPC | 8 | Versioned typed frame; mixing worker binaries across incompatible versions is unsupported. TUI protocol is version 1. |
| Configuration and persisted formats | Per format | Add migrations only with explicit backward/rollback analysis. |
| Android application ID | `dev.uhden.i2pd` | Namespace is `dev.uhden.i2pd.router`; changing the ID creates a separate installation. |
| Android version code | Base 4030100; arm64-v8a split 4030103 for 4.3.1 (published 4.3.0 used base 4030000 and arm64-v8a split 4030003) | Must be strictly above every published build for the same application ID and ABI. Retain the production signing certificate. |
| Service and path names | `i2pd`, `i2pd.conf`, `~/.i2pd`, `/var/lib/i2pd` | Keep existing service/data paths for package upgrades and state compatibility. |

## Tags, branches and release identity

- Stable releases are identified by **immutable annotated `vX.Y.Z` tags on
  validated `main` commits**. Create no release branches or version branches
  and never move, delete or replace a published tag.
- Security and bug fixes land on `main` and ship as a new tag. Older release
  lines are not maintained; the security policy lists the current published
  stable release and states that older tags receive no security updates.
- Before creating a tag, complete the required manual validation campaign on
  the exact candidate commit, resolve blocking findings, obtain independent
  code and artifact review, and check that the remote tag does not already
  exist.
- Sign the tag with the configured identity when available. Verify the tag
  object and peeled commit and record them in the release notes; see
  [reproducible builds](reproducible-builds.md).
- Candidate notes belong in `RELEASE.md` and `docs/releases/<version>.md`
  with an explicit **Publication pending** status. Replace pending text with
  verified results, asset names, digests and run links only after they exist.
  Never invent an artifact, checksum, tag or run identifier.
- After publication, the metadata update, recipe checks and Homebrew tap
  synchronization are recorded separately; they do not move the tag.

## Changelog and release notes

`CHANGELOG.md` uses Keep a Changelog headings. Keep the candidate section
accurate while unpublished, and add security fixes under the appropriate
version without claiming a historical tag was fixed when no matching tag or
verified asset exists. Release notes describe user-visible changes, upgrade
steps, retained limitations and verification commands; keep `RELEASE.md` and
`docs/releases/<version>.md` consistent with each other and fix relative
links for each location. Historical release pages are evidence for their own
revision only and do not validate later source.
