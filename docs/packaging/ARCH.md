<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/ARCH.

Documents the Arch Linux PKGBUILD recipes, split packages, build and
pacman validation commands and publication limits.
-->

# Arch Linux packages

The Arch Linux recipes live under [`contrib/arch/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/arch):

- [`contrib/arch/openi2pd/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/arch/openi2pd) — stable package
  set built from the published OpenI2Pd release source asset.
- [`contrib/arch/openi2pd-git/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/arch/openi2pd-git) — rolling
  package set built from a reviewed `main` commit, mirroring the stable
  split.

Each directory contains a `PKGBUILD`, its generated `.SRCINFO` and a
maintainer `README.md`. The recipes use CMake and Ninja, install the
systemd unit, sysusers/tmpfiles snippets, configuration and notices under
the preserved `i2pd` identifiers, and use `backup=()` for configuration
files. The stable recipe targets the published 4.3.1 release source archive;
the checked-in recipe and digest carry the verified 4.3.1 archive from the
post-publication metadata update. Use the Git variant to package a reviewed
commit from `main`.
See the [Pacman guide](PACMAN.md) for the
package split and the [compatibility matrix](COMPATIBILITY.md) for the
limits of the container tests. This project does not publish an AUR entry
or operate an Arch binary repository.

The checked-in stable `PKGBUILD` declares
`pkgbase=openi2pd` with `pkgname=('openi2pd' 'openi2pd-tui'
'openi2pd-tools' 'openi2pd-doc')` and `arch=('x86_64')`; the rolling
`openi2pd-git/PKGBUILD` mirrors the split as `openi2pd-git`,
`openi2pd-git-tui`, `openi2pd-git-tools` and `openi2pd-git-doc` with
matching `provides`/`conflicts` against the stable family. The daemon
package declares `provides=('i2pd' 'i2p-router')` and
`conflicts=('i2pd' 'i2pd-git')` (and the stable/git package sets conflict
with each other) so pacman does not install both OpenI2Pd and upstream
`i2pd` over the same `/usr/bin/i2pd`, `/etc/i2pd` and `i2pd.service` paths.
The build uses `I2PD_SERVICE_MANAGER=systemd`, enables CTest `unit` checks
in `check()`, installs no `/var` state payload, and does not enable or
start the daemon on installation. The `openi2pd-git` package set must not
be installed beside the stable `openi2pd` set. Both recipes use
`options=('!debug')` so makepkg emits exactly the four documented split
packages (daemon, TUI, tools and documentation) and no implicit `-debug`
archive. `CFLAGS` and `CXXFLAGS` include `-ffile-prefix-map`,
`-fdebug-prefix-map` and `-fmacro-prefix-map` mappings from `${srcdir}` to
the stable `/usr/src/openi2pd` prefix; the validation helper rejects any
extracted package payload that still embeds the temporary build path.

## Source and version contract

The checked-in stable recipe pins the verified published 4.3.1 release
source asset, updated by the post-publication metadata run `53299564819`:

```text
https://github.com/daviduhden/openi2pd/releases/download/v4.3.1/openi2pd-4.3.1-source.tar.gz
```

Its `sha256sums=()` value must be the real SHA-256 of that published asset
(`3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`),
matching `contrib/rpm/source.sha256`, the Homebrew formula and the
[release checksums](https://github.com/daviduhden/openi2pd/releases/download/v4.3.1/SHA256SUMS). Never invent or
copy a checksum from a different version or a locally generated archive.
The rolling `openi2pd-git` recipe uses a pinned
`openi2pd::git+https://github.com/daviduhden/openi2pd.git#commit=<reviewed-sha>`
source reference, derives `pkgver()` from the nearest annotated release tag
and uses `sha256sums=('SKIP')` only for that pinned VCS source; do not follow
a moving branch without recording the revision. `pkgver`/`pkgrel` and
`.SRCINFO` updates follow the [Pacman package contract](PACMAN.md) and are
synchronized with `tools/scripts/update-packaging-metadata.pl --check` (see
the script for `--write` after a verified release asset exists). Packaging-only
changes increment `pkgrel`; a new `pkgver` resets it to `1`. Do not add an
epoch unless a documented version-scheme migration requires it.

## Build commands

Build and test packages in a disposable Arch environment.
A normal Arch host with `base-devel` provides `makepkg`; install
`namcap` and `devtools` for linting and clean-chroot builds:

```sh
sudo pacman -S --needed base-devel namcap devtools
cd contrib/arch/openi2pd
makepkg --syncdeps --cleanbuild
makepkg --packagelist
namcap PKGBUILD
namcap ./*.pkg.tar.zst
```

Regenerate `.SRCINFO` after any `PKGBUILD` metadata edit and keep it in
sync without overwriting the checked-in copy until the diff is reviewed:

```sh
makepkg --printsrcinfo > /tmp/openi2pd.SRCINFO
diff -u .SRCINFO /tmp/openi2pd.SRCINFO
```

After reviewing the diff, write the generated metadata to `.SRCINFO`.

For clean-chroot validation, configure `devtools` (for example a
`/var/lib/archbuild/extra-x86_64` or `~/chroot/extra-x86_64` root with
`mkarchroot`/`makechrootpkg`). A representative clean-chroot build is:

```sh
makechrootpkg -c -r ~/chroot/extra-x86_64
```

The exact chroot path and repository configuration depend on the host; use
a clean chroot per target and record its mirror/package snapshot in CI
evidence. Clean-chroot builds avoid accidentally resolving dependencies
from the developer's installed system.

## Install, upgrade and removal

The [4.3.1 downloads](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1)
for Arch use the `arch-` prefix. Keep that prefix when verifying and
installing downloaded files. Locally built packages use these names.

```sh
sudo pacman -U ./openi2pd-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-tui-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-tools-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-doc-4.3.1-1-any.pkg.tar.zst
```

Use the exact filenames printed by `makepkg --packagelist` for the split
package names in the recipe; the published 4.3.1 package names use 4.3.1
and match the verified source archive digest.
Inspect ownership and file integrity:

```sh
pacman -Ql openi2pd
pacman -Qkk openi2pd
```

The package does not enable or start the service automatically. On a
systemd Arch host, review `/etc/i2pd/i2pd.conf` and enable explicitly:

```sh
systemctl is-enabled i2pd
sudo systemctl enable --now i2pd
systemctl status i2pd
journalctl -u i2pd -f
```

Arch's systemd sysusers/tmpfiles integration creates the `i2pd` account and
the `0700` `/var/lib/i2pd`, `/run/i2pd` and `/var/log/i2pd` directories from
the packaged snippets; verify them after installation. The service runs as
`i2pd` with the same `Type=exec`, `KillSignal=SIGINT`, `KillMode=mixed` and
`TimeoutStopSec=660` contract as the canonical unit. `i2pd-tui` is an
interactive client and has no service unit.

Configuration files under `/etc/i2pd` are listed in `backup=()`. On an
upgrade, pacman leaves modified configuration in place and writes the new
file as `<path>.pacnew`; review and merge it with `pacdiff` or a manual
diff before removing it. On removal, a modified backup file is preserved as
`<path>.pacsave`; back up keys and `/var/lib/i2pd` before removing the
package and delete state only manually. `/etc/i2pd/subscriptions.txt` is a
packaged sample; the live subscription path comes from the data directory
configuration (`addressbook.subscriptions`). The package must not ship
`/var/lib/i2pd` payload or delete administrator state in install scripts.

## Preserved identifiers and conflicts

The package names may be `openi2pd` (with split names) while the installed
technical identifiers remain:

- `/usr/bin/i2pd`, `/usr/bin/i2pd-tui`, native tools and `i2pdctl`;
- `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd`,
  `/usr/share/i2pd`;
- account/group `i2pd` and unit `i2pd.service`.

The alternative `/etc/openi2pd` path is not introduced; renaming persisted
paths requires a separate migration. The upstream Arch `i2pd` package (if
installed) conflicts with these paths; stop its service, back up
`/etc/i2pd` and `/var/lib/i2pd` privately, remove it before installing
OpenI2Pd, and never install both. The `openi2pd-git` and stable sets also
conflict.

## Validation status and limits

The manual `arch-artix.yml` workflow is prepared with an `arch-artix`
matrix for official Arch Linux and Artix OpenRC/runit/s6/dinit containers
plus `openi2pd-git` stable/git recipe rows: it prepares a deterministic
source archive, renders the checked-in `PKGBUILD` against that archive for
each split package, builds with `makepkg` into the explicit PKGDEST, compares
generated `makepkg --printsrcinfo` with checked-in `.SRCINFO`, runs namcap,
inspects package metadata, rejects `/var` and `/run/i2pd` payloads, verifies
that the built package names exactly match the `.SRCINFO` pkgname list (so a
missing package or implicit `-debug` archive fails), extracts each package
and rejects embedded temporary srcdir paths, performs
pacman install/reinstall/dotted-pkgrel-upgrade/remove checks and validates
init-service files statically. Namcap `E:` diagnostics fail the row;
per-package `W:` warnings are counted against `NAMCAP_MAX_WARNINGS` (default
0), and `contrib/ci/arch-build-test.sh --self-test` exercises the diagnostic,
package-set and payload predicates without building packages. The helper
also records a summary count for namcap diagnostics instead of hiding them
in a log. Official Arch/Artix container images set
pacman `NoExtract` rules for `/usr/share/doc`, `/usr/share/man` and
`/usr/share/info`, so the helper verifies those package-owned paths through
pacman's file lists while checking other installed payload on disk. Each row
builds and tests the base package, then builds a dotted-pkgrel upgrade
package with `--nocheck` and `BUILD_TESTING=OFF` (the installed payload is
identical; only reproducibility of pacman upgrade behavior is tested). The
container budget is 4.5 hours (5-hour job) so the two LTO compiles finish
even with ten concurrent rows; shorter budgets truncate otherwise valid
upgrade builds. Package installation retries transient mirror/download
failures with bounded backoff before failing. For the `openi2pd-git`
recipe the temporary
render uses the archived product version as `_source_dir` and a static
`pkgver()` hook, leaving the checked-in VCS source and commit pin intact. An
opt-in `arch-clean-chroot` job requires a privileged container and Arch
`devtools`; container outputs are chowned to the runner before finalization.
The workflow never starts an init system or service and never publishes
packages. Historical manual run `51612639313` on `79cf34a95` passed both
Arch rows and all Artix rows through `makepkg`, generated/checked-in
`.SRCINFO`, install/reinstall, dotted-pkgrel upgrade, remove/purge,
account/directory checks and static init assets; its namcap step only
logged output without enforcing `E:` diagnostics or the package set, so it
does not validate the strict helper or the corrected recipes on the current
revision. [Run 52054829482](https://github.com/daviduhden/openi2pd/actions/runs/52054829482)
passed both Arch container rows with the stricter checks on `083c2f235`.
The published 4.3.1 exact-SHA campaign passed the strict Arch and Artix
container checks on `ee73c813d` in
[run 53281992091](https://github.com/daviduhden/openi2pd/actions/runs/53281992091);
the post-publication recipe validation
[run 53321324171](https://github.com/daviduhden/openi2pd/actions/runs/53321324171)
passed on `942358557` after a transient `test-clientcontext-registry`
port-bind failure in `53303844522` (fresh dispatch; clean-chroot skipped).
The historical 4.3.0
[run 53075127925](https://github.com/daviduhden/openi2pd/actions/runs/53075127925)
passed on `089cd1795`, and its post-publication validation
[run 53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079)
passed on `4aed8768c`. The opt-in `arch-clean-chroot` job was not selected
and remains pending. No init-manager service start/stop,
sysusers manager runtime, `.pacnew` interactive merge or booted-host runtime
test has run; no AUR or official Arch repository submission exists. See the
[compatibility matrix](COMPATIBILITY.md) for scope and remaining
**Pending CI** service/runtime cells.
