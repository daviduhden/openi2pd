# Packaging and CI maintainer notes

These notes cover the manual packaging validation helpers in this
directory and the workflows that call them. All of the workflows are
manual-only (`workflow_dispatch`); they create artifacts and evidence
only and never tag, sign, publish, commit or push. Agents must not
dispatch workflows or run builds, tests, package tools or VM jobs
locally. Local work is static review plus compile-free checks.

## Workflows and helpers

- `.github/workflows/packaging.yml` runs the compile-free service,
  build-system, SELinux, packaging, workflow, shell-policy, packaging
  inventory, metadata, documentation-link and documentation-nav contracts,
  checks AppArmor profiles with `apparmor_parser -Q -T`, stages every
  installable `I2PD_SERVICE_MANAGER` component (including `dinit` at
  `/etc/dinit.d/i2pd`) without building the router, builds the static
  musl package and container image, and builds/tests the Debian binary
  packages.
- `.github/workflows/rpm-distribution.yml` runs the Fedora RPM build
  matrix (`fedora:44`, `fedora:45`, `fedora:rawhide`), SELinux policy
  compilation, a privileged mock rebuild and opt-in Fedora Cloud/bootc
  VM validation. `vm-capability` always reports the runner's
  `/dev/kvm` state and whether VM jobs were requested. `run_vm`,
  `run_atomic_vm` and `atomic_tcg` default to `false`; the Atomic job
  requires readable/writable `/dev/kvm` unless `atomic_tcg` is explicitly
  selected for slow TCG. `pinned_images` pins the reviewed Fedora
  container and bootc base/builder digests. Hosted runners commonly lack
  KVM, so do not treat a skipped VM job or the capability report as VM
  validation. The Mock job uses a 3.5-hour container budget (5-hour job)
  and captures container and build logs on failure
  or timeout and reports an explicit no-RPMs diagnostic.
- `.github/workflows/debian-derivatives.yml` validates the common
  Debian source package on official `debian:stable`, `debian:testing`,
  `debian:unstable`, `devuan/devuan:stable`, `devuan/devuan:testing`,
  `devuan/devuan:unstable`, `ubuntu:24.04`, `ubuntu:26.04` and
  `ubuntu:26.10` containers with a verified digest for each pinned image.
  It builds the source and binary packages from a clean source extraction,
  enables Ubuntu `universe`, runs `lintian`, installs/reinstalls/removes/purges
  in the disposable container, installs `systemd` where available without
  starting services, runs the smoke test after reinstall/upgrade and parses
  the installed AppArmor profiles without kernel loading.
  `run_upgrade_lifecycle` (default `true`) builds a bumped `+ci1` Debian
  revision on Debian stable; `run_ubuntu_upgrade_lifecycle` (default
  `false`) does the same on Ubuntu 24.04. `autopkgtest` runs on
  Debian/Ubuntu and is now requested on Devuan as well; a missing Devuan
  `autopkgtest` package fails explicitly. `run_piuparts` (default `false`)
  runs host `piuparts` in a clean chroot against the Debian stable package
  artifact. The workflow declares `actions: read` for artifact download.
- `.github/workflows/arch-artix.yml` validates the checked-in
  stable and `openi2pd-git` `contrib/arch/` and `contrib/artix/`
  `PKGBUILD` recipes on official `archlinux:base-devel` and Artix
  `base-openrc`, `base-runit`, `base-s6` and `base-dinit` containers. It
  runs `makepkg`, compares rendered `makepkg --printsrcinfo` with the
  checked-in `.SRCINFO`, runs `namcap`, inspects package metadata and
  payload policy, checks pacman install/reinstall/dotted pkgrel upgrade/
  remove, validates static init files and asserts Artix packages carry no
  systemd unit/libsystemd dependency. `run_clean_chroot` (default `false`)
  runs the privileged Arch `devtools` clean-chroot build; it requires
  mount/namespace privileges and reports failure rather than falling back
  to a dirty build.
- `.github/workflows/apparmor-reproducibility.yml` parses the router,
  TUI and container AppArmor profiles in memory-only mode inside Ubuntu,
  checking anchored `mixr`, brace balance, ancestor/TUI/container rules and
  forbidden complain/unconfined/permissive/dontaudit rules while recording
  `enforcement=not-tested-in-container`. It also builds the Debian
  source/binary packages twice from identical `/work` paths and compares
  package artifacts by SHA-256 and `diffoscope`; any byte difference or
  diffoscope tool failure/timeout fails the comparison. Container outputs
  are chowned to the runner before finalization. Evidence includes the
  reproducible source archive.
- `.github/workflows/homebrew-formula.yml` validates the Linux formula on
  x86_64 and arm64 runners, validates the tap copy through `--tap-formula`,
  requires canonical `i2pd` paths and can build source bottles as evidence
  only; bottles are never published.
- `.github/workflows/packaging-metadata.yml` runs the metadata
  synchronizer check and, on an explicit write dispatch, requires
  Debian/Android version preconditions before updating owned metadata,
  validates `--changelog-date` round-trip, moves evidence logs outside the
  tracked diff, and prepares a patch including newly created packaging
  files via `git add -N` while excluding `metadata-out`. It never commits
  or pushes.

Helper commands:

- `contrib/ci/prepare-source-archive.sh [OUTPUT_DIR]` builds two
  byte-identical `git archive --format=tar --prefix="openi2pd-<version>/"`
  streams with `gzip -n`, compares them, verifies the archive commit id by
  decompressing to the temporary work directory (avoiding a gzip-SIGPIPE
  pipeline under pipefail), writes `source.sha256` and
  `source-reproducibility.txt`, and exports `I2PD_VERSION`,
  `SOURCE_ARCHIVE`, `SOURCE_SHA256_FILE`, `SOURCE_REVISION` and
  `SOURCE_DATE_EPOCH` through `GITHUB_ENV`.
- `contrib/ci/finalize-artifacts.sh OUTPUT_DIR PLATFORM VARIANT [IMAGE]`
  writes `BUILDINFO` and recursive `SHA256SUMS`, verifies the checksums
  and makes artifacts readable. It never uploads or publishes.
- `contrib/ci/debian-derivative-test.sh` runs as root inside a
  Debian-derived container. `MODE=full` builds, lints, inspects,
  installs, reinstalls, runs the smoke test, removes and purges the package
  and writes evidence; `MODE=upgrade-lifecycle` builds and installs a bumped
  revision upgrade; `MODE=repro-build` only emits package artifacts for
  comparison. It enables Ubuntu `universe`, installs optional `autopkgtest`
  only when requested and `systemd` only when available (without starting
  services), writes a temporary `/usr/sbin/policy-rc.d` returning 101 so
  package installation does not start the daemon, chowns output to
  `HOST_UID`/`HOST_GID` when set, and never claims a service or
  enforcing-kernel test.
- `contrib/ci/arch-build-test.sh` runs as root inside an Arch/Artix
  container. It renders temporary copies of the checked-in `PKGBUILD`s
  against the deterministic source archive and checksum (the tracked
  release source URL/checksum is not modified), checks `I2PD_VERSION`
  parity, builds split packages with `makepkg` into the explicit PKGDEST,
  compares generated/checked-in `.SRCINFO`, rejects `/var` and `/run/i2pd`
  package payloads, runs `namcap`, performs pacman lifecycle checks with
  dotted pkgrel upgrade derivation and validates init files statically.
  For git recipes the temporary copy points `_source_dir` at the archived
  product version and replaces `pkgver()` with the static product version
  so the local archive needs no `.git` checkout; the checked-in VCS recipe
  and commit pin stay unchanged. Artix packages are checked for no systemd
  unit/libsystemd dependency; the helper notes whether Artix
  `esysusers`/`etmpfiles` are available. Official Arch/Artix images apply
  pacman `NoExtract` rules to `/usr/share/doc`, `/usr/share/man` and
  `/usr/share/info`; the helper therefore validates those package-owned
  paths against pacman's file lists while checking binaries, configuration,
  certificates, sysusers/tmpfiles and service assets on disk. Shell init
  scripts with `sh`/`bash`/`dash`/`ksh` shebangs are syntax-checked with
  `sh -n`; s6 `execlineb` scripts are validated by their static checks.
  `BUILD_MODE=clean-chroot` requires
  `devtools` and a privileged container; `VALIDATE_UPGRADE=0` skips the
  upgrade rebuild. Each row builds/tests the base package and then a
  dotted-pkgrel upgrade package with `--nocheck` and `BUILD_TESTING=OFF`
  (same installed payload, two LTO compiles), so the workflow allows a
  4.5-hour container and 5-hour job budget; package installation retries
  transient mirror/download failures with bounded backoff. Container output
  is chowned to the runner when `HOST_UID`/`HOST_GID` are set.
- `contrib/ci/apparmor-validation.sh OUTPUT_DIR [PROJECT_ROOT]` installs
  `apparmor` only if needed, runs `apparmor_parser -Q -T` in
  memory-only mode for the maintained profiles, checks anchored `mixr`,
  brace balance, ancestor/TUI/container rules and rejects
  complain/unconfined/permissive/dontaudit rules after stripping comments,
  and writes a report that explicitly records container enforcement as not
  tested.
- `contrib/ci/reproducibility-compare.sh DIR_A DIR_B REPORT_DIR`
  compares matching binary and source package artifacts (`.deb`, `.ddeb`,
  `.dsc`, source tarballs) with SHA-256 and runs `diffoscope` for each pair;
  `.buildinfo`/`.changes` are excluded because `Build-Date` is wall-clock
  metadata. It truncates `SHA256SUMS.a`/`SHA256SUMS.b` per run, exits
  non-zero when package bytes differ or diffoscope fails/times out even if a
  SHA matches, and records the result in `comparison.txt` and per-file
  diffoscope reports.
- `contrib/ci/fedora-rpm-build.sh` runs in a Fedora container as root.
  It installs build packages with dnf, verifies the local source archive
  and manifest, builds the SRPM/binary RPMs (and an optional release-2
  upgrade set for the VM job), checks package split/payloads/scripts/
  checksums, runs `rpmlint` and writes `SHA256SUMS` and `BUILDINFO` into
  the workspace output directory; it chowns output to `HOST_UID`/`HOST_GID`
  when supplied.
- `contrib/ci/fedora-vm-test.sh` boots a Fedora Cloud qcow2 image with
  QEMU and runs the traditional install/upgrade/remove validation, deriving
  a longer default boot timeout for TCG.
- `contrib/ci/fedora-atomic-vm-test.sh` builds a derived bootc image,
  converts it to qcow2 with bootc-image-builder and boots it with KVM (or
  opt-in TCG when `ATOMIC_VM_ALLOW_TCG=1`) for the bootc/rpm-ostree
  validation oneshot; it installs unsigned local CI RPMs with
  `--nogpgcheck`/`localpkg_gpgcheck=False`, cleans package residue and
  records image provenance.

The workflows consume `debian/`, `contrib/rpm/i2pd.spec`,
`contrib/selinux/openi2pd.*`, `contrib/apparmor/*`,
`contrib/arch/**/PKGBUILD`, `contrib/artix/**/PKGBUILD`,
`contrib/homebrew/Formula/openi2pd.rb`,
`tools/scripts/update-packaging-metadata.pl` and the compile-free
`tests/check-*` contracts; keep those packaging inputs and checkers
synchronized with these helpers.

## Pre-release source archive

The published v4.1.0 release source asset predates the current SELinux,
AppArmor and multi-distribution packaging metadata. For manual CI of the
current main revision while the product version remains 4.1.0, the
workflows build a deterministic source archive from the checked-out
commit inside the runner:

```text
git archive --format=tar --prefix=openi2pd-<version>/ HEAD | gzip -n
```

They name it `openi2pd-<version>-source.tar.gz`, create a temporary
`source.sha256` manifest matching that archive (stored in `dist/` by
`prepare-source-archive.sh`), copy the archive and temporary manifest
into each build environment, and record the commit in `BUILDINFO` and
workflow provenance. The RPM workflow copies them under the spec
Source0 basename and `SOURCES/source.sha256`; the Arch/Artix helper
substitutes only the temporary copy of each `PKGBUILD` in its build
directory. None of these workflows downloads the old release asset or
modifies the tracked `contrib/rpm/source.sha256`, `contrib/arch/*/PKGBUILD`
or `contrib/artix/*/PKGBUILD` checksum. Those tracked values remain the
authority for official releases; the metadata updater updates them when
a new release is published.

## Artifact naming and contents

Artifacts are evidence only; no workflow pushes to a distribution
repository, AUR/COPR, PPA, Launchpad, Homebrew tap or GitHub Release.
Names are unique per workflow variant:

- Fedora: `rpm-fedora-<release>` (RPMs/SRPMs, `rpmlint.log`,
  `SHA256SUMS`, `BUILDINFO`, provenance), `i2pd-selinux-policy`,
  `mock-fedora-45`, `fedora-vm-capability`, `fedora-vm-validation-evidence`
  and `fedora-atomic-vm-evidence`.
- Debian derivatives: `deb-debian-stable`, `deb-debian-testing`,
  `deb-debian-unstable`, `deb-devuan-stable`, `deb-devuan-testing`,
  `deb-devuan-unstable`, `deb-ubuntu-24.04`, `deb-ubuntu-26.04`,
  `deb-ubuntu-26.10`, `deb-debian-upgrade-lifecycle`,
  `deb-ubuntu-upgrade-lifecycle` and `deb-piuparts-<distribution>`.
  Each contains `base/` or `upgrade/` `.deb`/`.ddeb`/`.dsc`/`.changes`/
  `.buildinfo`/orig and Debian tar files, build/lintian/autopkgtest
  logs, metadata, `BUILDINFO` and `SHA256SUMS` as applicable.
- Arch/Artix: `pkg-arch`, `pkg-arch-git`, `pkg-artix-openrc`,
  `pkg-artix-git-openrc`, `pkg-artix-runit`, `pkg-artix-git-runit`,
  `pkg-artix-s6`, `pkg-artix-git-s6`, `pkg-artix-dinit`,
  `pkg-artix-git-dinit` and `pkg-arch-clean-chroot`, with
  `.pkg.tar.zst` split packages under `packages/base` and
  `packages/upgrade`, `.SRCINFO` files, metadata/namcap/init evidence and
  `BUILDINFO`/`SHA256SUMS`.
- Security/reproducibility: `apparmor-profiles-report`,
  `reproducibility-debian` and `reproducibility-source-archive`.
- Existing packaging jobs retain `debian-packages-and-logs`,
  `debian-debug-symbols`, `static-musl-packages` and their checksums.

## Image selection and discovery

Fedora defaults to `fedora:44`, `fedora:45` and `fedora:rawhide`;
SELinux, Mock and VM jobs use Fedora 45. The Cloud VM helper discovers
the newest matching `Fedora-Cloud-...qcow2` under
`dl.fedoraproject.org/pub/fedora/linux/releases/<release>/Cloud/x86_64/images/`,
downloads a checksum file and verifies SHA-256 before boot. A mirror can
be supplied with `FEDORA_CLOUD_BASE_URL`; no checksum check may be
skipped. The bootc base image defaults to
`quay.io/fedora/fedora-bootc:45`, and the builder defaults to
`quay.io/centos-bootc/bootc-image-builder:latest`. With `pinned_images`
selected, the workflow pins both to verified manifest-list digests
(`fedora-bootc:45@sha256:2f7f370afc8062516078752ca0892ce07ae38c9b356705d57a56f63d76dff8f9`
and `bootc-image-builder:latest@sha256:705513cdf429c3c02828b213a40ae37990499dcd95870ba70a64c505b2a43e5d`);
still record the inspected image identity from the artifact.

Debian derivatives use official `debian:stable/testing/unstable`,
`devuan/devuan:stable/testing/unstable`, `ubuntu:24.04`, `ubuntu:26.04` and
`ubuntu:26.10`.
Arch uses `archlinux:base-devel`; Artix uses the official
`artixlinux/artixlinux:base-{openrc,runit,s6,dinit}` images. The
AppArmor job uses `ubuntu:24.04`; reproducibility uses `debian:stable`.
Each workflow has a `pinned_images` boolean that switches to reviewed
`@sha256:` manifest digests embedded in the workflow. Tags are mutable;
refresh the digests deliberately. The reviewed digests are a snapshot
from the official registries, not a guarantee of future tag resolution.

## Container, VM and real-init/security boundaries

Container jobs validate builds, package split/payload paths and
ownership, absence of `/var/lib/i2pd` and `/var/log/i2pd` package
payload on RPMs, `config(noreplace)`/`backup()` metadata, RPM systemd
macro expansion, provides/requires, checksums, `rpm -K`, `rpmlint`,
`lintian`, `namcap`, desktop-file validation, SELinux policy
compilation, AppArmor parser syntax and the metadata/static contracts.
They do not boot a kernel, prove SELinux/AppArmor enforcing behavior, run
a real systemd/OpenRC/runit/s6/dinit supervisor or service lifecycle,
verify boot-time sysusers/tmpfiles hooks, prove AVC absence, or validate
immutable `/usr`, rpm-ostree layering/override/rollback or bootc
upgrade/rollback. Do not turn a green container lane into those claims.

- Debian/Devuan/Ubuntu container jobs install and remove packages in a
  disposable root filesystem with `policy-rc.d` preventing service
  starts. They verify conffile preservation, maintainer-script syntax,
  directory/user modes, installed binaries/tools/man/docs, AppArmor
  parse and purge semantics; they do not prove a running service. The
  upgrade lifecycle job builds a bumped `+ci1` revision to exercise
  upgrade preservation; Devuan systemd-DEP-8 and SysV runtime behavior
  remain pending a real VM or non-systemd runner.
- Arch/Artix container jobs validate `makepkg`, pacman metadata and
  package install/remove plus static init-file syntax/content. Systemd
  sysusers/tmpfiles utilities are invoked in the Arch container where
  available; Artix relies on its `esysusers`/`etmpfiles` package hooks
  when present. No init manager is started. The optional clean-chroot
  job uses a privileged container with `devtools`; if mount/namespace
  privileges are unavailable it fails explicitly.
- The `run_clean_chroot` and `run_piuparts` lanes are opt-in because
  they need privileged/chroot capabilities or host tooling. They fail
  rather than silently downgrading to an unprivileged check.
- The Fedora Cloud VM validates the traditional service lifecycle,
  SELinux enforcing mode/loaded policy/labels, sysusers/tmpfiles
  ownership, disabled-by-default service state, start/restart/stop
  without i2pd AVCs, a local release-2 upgrade preserving
  `/etc/i2pd/i2pd.conf` and `/var/lib/i2pd` markers, and removal
  preserving `/var/lib/i2pd`. It does not test a full reboot or
  rollback and falls back to slow TCG without KVM.
- The Fedora Atomic VM validates a derived bootc image's
  `bootc container lint`, read-only `/usr`, bootc or rpm-ostree status,
  SELinux enforcing/labels, sysusers/tmpfiles directories, systemd unit
  verification, i2pd start/stop without AVCs and `/etc` plus
  `/var/lib/i2pd` writable markers. It requires `/dev/kvm` and rootful
  podman/uidmap; it does not replace a layered rpm-ostree install/reboot
  or bootc upgrade/rollback test.
- AppArmor containers parse profiles with `-Q -T` (memory-only) and
  record that kernel enforcing behavior and AVC absence are untested.
  SELinux compile/Mock jobs compile and inspect policy in containers;
  enforcing-mode validation requires the booted Fedora VM and real
  labels/AVCs.

## Reproducibility limits

Source archive determinism is tested (`git archive` + `gzip -n`, `cmp`
and matching SHA-256 in `source-reproducibility.txt`). Binary/package
reproducibility is **not claimed**. The Debian reproducibility job builds
the same source twice with `SOURCE_DATE_EPOCH`, fixed `/work` paths and
`DEB_BUILD_OPTIONS=parallel=1`, then compares package artifacts with
SHA-256 and `diffoscope`; it fails on any difference and records
limitations. Even a passing run proves only that image/toolchain pair.
RPM, Arch/Artix, Homebrew, static musl and container image builds lack
two-build comparison and snapshot-pinned dependency repositories; do
not claim reproducible packages from source-archive evidence. Pinned
image digests reduce, but do not eliminate, mutable in-image package
repositories.

## Pending validation

No workflow or package build in this tree has been executed for the
current local changes; every lane is **Implemented / static**,
**Pending CI compilation** and/or **Pending CI tests**. Historical
manual runs `51415543068` (Fedora `pkgconfig(systemd)`, SELinux
`portcon`, Mock timeout/exit 137, Atomic VM missing KVM),
`51415564251` (service-contract checker), `51415562961` (Agent Skills
inventory) and `51415543679` (Homebrew style) are recorded
in `docs/ci.md`/`docs/BUILD-REGRESSIONS.md` and do not validate the
current revision. Helper scripts are maintained with executable mode and
workflows invoke them through `bash` where a shell is required. Dispatch
the manual packaging workflows only after
the tree is published and review every run, artifact checksum and
capability report; do not invent outcomes for in-progress, skipped or
unavailable jobs. The `docs/packaging/` pages are owned by the
documentation workstream; proposed documentation cross-links should be
coordinated there without changing these evidence boundaries.
