<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/REPRODUCIBILITY.

Documents source-archive determinism versus binary reproducibility,
current pinning gaps and required CI evidence.
-->

# Reproducibility and reproducible builds

Reproducibility has two distinct meanings and claims must not be merged:

1. **Source archive and checksum reproducibility** — the source tarball
   can be regenerated bit-for-bit from a recorded Git commit and its
   SHA-256 is identical.
2. **Binary/package reproducibility** — two independent builds of the same
   source with the same toolchain, environment and normalized metadata
   produce identical executable or package bytes (or a documented,
   reviewed set of differences only).

The project has evidence for deterministic source archives, pinned source
checksums and, for Debian stable packages, a passing two-build package-byte
comparison with `diffoscope` in manual run `51612724948` on `79cf34a95`
(every actual binary/source package artifact identical; only excluded
`.buildinfo`/`.changes` wall-clock metadata differed). RPM, static musl,
container, Arch/Artix and Homebrew binary reproducibility remain **Pending
CI**, and no general binary-reproducibility claim is made.

## Source archives and checksums

The shared helper `contrib/ci/prepare-source-archive.sh` used by the new
Debian-derivative, Arch/Artix, AppArmor/reproducibility and Fedora manual
workflows builds two independent archives with

```sh
git archive --format=tar --prefix="openi2pd-<version>/" HEAD | gzip -n
```

compares them byte-for-byte (`cmp 1.tar.gz 2.tar.gz`), runs `gzip -t`,
verifies `git get-tar-commit-id` returns the checked-out commit and writes
the archive, `source.sha256` and `source-reproducibility.txt` (commit,
archive digest, `SOURCE_DATE_EPOCH`, prefix and identical-copies marker) as
short-retention evidence; it never publishes or changes
`contrib/rpm/source.sha256`. `gzip -n` suppresses the timestamp/name in the
gzip header, and `git archive` derives entry contents and ordering from the
Git tree. The separate `release-preparation.yml` source job also builds two
archives, verifies selected extracted files (`LICENSE`, `NOTICE`,
`tools/LICENSE`, `docs/LICENSE`, `libi2pd/version.h`) against the worktree
and writes `BUILDINFO`/`SHA256SUMS`.

The manual `rpm-distribution.yml` Fedora jobs reuse
`contrib/ci/prepare-source-archive.sh` for pre-release validation archives
instead of duplicating the archive logic. They derive `dist/BUILDINFO` and
the exported `SOURCE_REVISION`, `SOURCE_ARCHIVE` and `SOURCE_DATE_EPOCH`
variables from `dist/source-reproducibility.txt`; the source archive is
verified by decompressing to a temporary file before `git get-tar-commit-id`
(avoiding a gzip SIGPIPE hazard under `pipefail`). These validation archives
are separate from the tracked `contrib/rpm/source.sha256`, which currently
pins the published 4.3.0 release asset
(`bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`)
after post-publication metadata review. The 4.3.1 preparation targets the
next release and leaves this pin and digest unchanged until verified 4.3.1
publication and the post-publication metadata update; do not invent a 4.3.1
digest. Never update the tracked checksum to match a generated tree archive. The stable and git spec `%prep` guard fails clearly
when an archive lacks the current SELinux packaging files.

The published 4.1.0 source archive and its recorded checksum in the
[4.1.0 readiness register](../release/4.1.0-readiness.md) are historical
release evidence. The 4.3.0 release-preparation run `53074643554` on
`089cd1795` independently reproduced source archive SHA-256
`bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`, and the
AppArmor/reproducibility run `53075101219` passed its comparison lane. They
do not establish byte-identical binaries for new packaging or a different
compiler/toolchain.

## Per-format reproducibility considerations

### RPM (Fedora)

The Fedora build helper (`contrib/ci/fedora-rpm-build.sh`) sets
`SOURCE_DATE_EPOCH`, `--define "_buildhost openi2pd-ci"`,
`--define "use_source_date_epoch_as_buildtime 1"` and
`--define "clamp_mtime_to_source_date_epoch 1"`, and requests
`debuginfo`/`debugsource` subpackages. These reduce timestamp and build-host
variation, but binary RPM reproducibility still depends on the exact Fedora
release, compiler, linker, OpenSSL/Boost/zlib/miniupnpc versions, RPM
version, filesystem ordering and debuginfo tooling. The workflow records
image identities (optional digest pins for `fedora:44`/`45`/`rawhide` and
the actual pulled image ID/repo digests) and package versions in logs, not
in a normalized manifest that proves equality across runs. Fedora 44, 45
and Rawhide use different toolchains and must each be evaluated separately.
No two-build RPM comparison has passed; do not claim reproducible Fedora
packages.

### Debian, Devuan and Ubuntu

`debian/rules` uses `dpkg-buildflags`, `RelWithDebInfo`,
`DEB_BUILD_MAINT_OPTIONS = hardening=+all
reproducible=+timeless,+fixfilepath,+fixdebugpath`, a preserved or
changelog-derived `SOURCE_DATE_EPOCH`, `dh_strip`, `dh_dwz
--no-dwz-multifile` and debhelper output. These flags normalize timestamps,
build paths and debug paths, but reproducibility still depends on the exact
debhelper/dpkg/dwz/toolchain/package versions and generated maintainer-script
content. Debian 13, testing and Ubuntu releases differ in those versions,
and the `.ddeb` (Ubuntu) versus `-dbgsym_*.deb` (Debian) naming is a
packaging difference, not a guarantee.

A manual `apparmor-reproducibility.yml` workflow is prepared with a
`debian-reproducibility` job that builds Debian packages twice from
identical input paths in separate containers (`MODE=repro-build`), then runs
`contrib/ci/reproducibility-compare.sh` to compare reproducible binary and
source package artifacts (`.deb`, `.ddeb`, `.dsc`, `.orig.tar.*`,
`.debian.tar.*`) by SHA-256 and per-artifact `diffoscope` reports; it
truncates the per-run `SHA256SUMS.a`/`SHA256SUMS.b` files, fails on a byte
difference or any diffoscope tool failure/timeout even when SHA digests
match, and uploads evidence only without publishing. `.buildinfo` and
`.changes` are excluded because `dpkg-genbuildinfo` embeds the wall-clock
`Build-Date` (and `.changes` embeds the buildinfo checksum); the actual
packages were byte-identical in the `2f03deae6` run. Manual run
`51612724948` on `79cf34a95` passed the Debian comparison: every `.deb`,
`.ddeb`, `.dsc`, `.orig.tar.*` and `.debian.tar.*` artifact was
byte-identical between the two clean builds, with diffoscope status 0;
only excluded `.buildinfo`/`.changes` metadata differed. This validates
Debian package-byte reproducibility for that run only; RPM, static musl,
container and other formats still lack two-build evidence. The static
Debian package under `contrib/static/debian/` is separate and has
additional toolchain/network gaps below.

### Arch Linux and Artix Linux

`makepkg` records `pkgver`/`pkgrel`, `BUILDINFO` (installed package
versions, build environment, options) and package metadata. Package
reproducibility requires matching the `makepkg.conf` build flags, compiler,
binutils, dependency versions, `SOURCE_DATE_EPOCH` (or equivalent
`makepkg` reproducible timestamp handling) and filesystem order. Arch and
Artix are rolling distributions, so a recipe validated on one day's
repositories is not byte-reproducible against another day's snapshot.
Neither Arch nor Artix has a clean-chroot two-build comparison or
`diffoscope` report in this repository; historical package build/install
lifecycle validation passed in run `51612639313` on `79cf34a95`, but byte
reproducibility is not claimed. The current recipes add stable
`-ffile-prefix-map`/`-fdebug-prefix-map`/`-fmacro-prefix-map` flags and
reject payloads containing the temporary build path; those corrections
require fresh manual CI and do not by themselves establish reproducible
Arch/Artix packages.

### Homebrew on Linux

The formula declares `deny_network_access!`, uses CMake/Ninja and Homebrew
dependency prefixes (`zlib-ng-compat` for the zlib compatibility API), and
does not download source dependencies during the build. The formula and
validation workflow remain pinned to the published v4.3.0 release source
archive, not a newer `main` commit, until the post-publication metadata
update for 4.3.1 after verified release publication. That supports an **offline source build**
once Homebrew's own bottles/dependencies are installed, but it is not binary
reproducibility:
Homebrew prefixes (`/home/linuxbrew/.linuxbrew` or custom), Cellar version
paths, linker rpaths, bottle relocations, compiler selection and CMake
build paths influence the binary. No `brew bottle` two-run byte comparison
or diffoscope result exists; bottles are optional evidence artifacts only
and are never published.

### Static musl, container and OpenBSD

The static build path has known pinning limitations:

- `contrib/static/build-musl.sh` runs `apk add --no-cache` against the
  Alpine repository configured in the image. It pins neither individual
  package versions nor an Alpine repository snapshot, so dependency
  versions and therefore the linked static binary can change between runs.
- The `packaging.yml` static-musl job defaults to `alpine:3.24.4` and
  `debian:trixie` tags; the optional `pinned_static_images` dispatch input
  switches to reviewed digests, but the default tag is mutable. Even with
  pinned images, `apt-get update`/`dnf install` inside `contrib/static/package.sh`
  installs mutable distribution package versions.
- `contrib/static/package.sh` now honors `SOURCE_DATE_EPOCH` for the
  generated Debian changelog date when it is set (and fails on a non-integer
  value), replacing the previous unconditional `date -R`. When
  `SOURCE_DATE_EPOCH` is unset, the changelog date still uses the current
  wall clock; the manual workflow does not export it to the static package
  step by default. The script also creates a temporary `mktemp` workspace,
  and package payload/debug metadata are not normalized across builds.
- The container image uses `alpine:3.25.1` tags with `apk add --no-cache`;
  there is no digest pin, repository snapshot or two-build image digest
  comparison. The static and container jobs build local artifacts only;
  no package/image reproducibility claim follows from a successful build.
- OpenBSD builds via the port template use the host ports tree and system
  toolchain; no reproducible port build or package comparison exists.

## What is required before claiming binary reproducibility

The `apparmor-reproducibility.yml` Debian comparison run `51612724948` on
`79cf34a95` passed two clean builds and diffoscope for the binary/source
package artifacts; the remaining formats/infrastructure still require
equivalent evidence. Any future reproducibility claim must record all of
the following in manual CI evidence on the exact published revision:

1. **Pinned inputs**: base image digests, distribution repository snapshots
   or explicit package version manifests, compiler/binutils versions,
   CMake/Ninja/debhelper/RPM/makepkg versions, library versions and the
   source archive SHA-256.
2. **Normalized build environment**: fixed build path and prefix maps
   (`-ffile-prefix-map`, `-fdebug-prefix-map`, `-fmacro-prefix-map` where
   supported), `SOURCE_DATE_EPOCH` set consistently for packages, debug
   info and archives, sorted deterministic archive/file ordering, fixed
   locale/timezone (`LC_ALL=C`, `TZ=UTC`) and documented debuginfo split
   policy.
3. **Two independent builds** of the same source and inputs, ideally on
   separate runners/containers, with identical package payloads (or an
   explicit allowlist of non-semantic differences).
4. **Mechanical comparison** using `diffoscope` or an equivalent recursive
   comparator over binaries, packages, debug symbols and archives, with
   the report uploaded as short-retention evidence. Source checksum
   equality alone is not binary evidence.
5. **Per-format scope limits**: document differences for `.ddeb`/`.deb`,
   RPM debuginfo/debugsource, static musl and container layers, and avoid
   generalizing one format's evidence to another.
6. **An explicit status update** in the compatibility matrix and release
   readiness records tied to the exact CI run ID and revision.

Debian stable package-byte reproducibility is validated by run
`51612724948` on `79cf34a95` for the artifact classes listed above; all
other binary/package reproducibility remains **Pending CI** and the project
claims only deterministic source archive generation, pinned published
source checksums and that scoped Debian package result.
