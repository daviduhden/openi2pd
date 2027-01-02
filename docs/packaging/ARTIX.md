<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/ARTIX.

Documents Artix Linux packaging and init-specific OpenRC, runit, s6
and dinit variants without a mandatory systemd dependency.
-->

# Artix Linux packages

Artix Linux recipes live under [`contrib/artix/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/artix).
The maintained set provides the base package under
[`contrib/artix/openi2pd/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/artix/openi2pd) (with a rolling
[`contrib/artix/openi2pd-git/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/artix/openi2pd-git) variant)
and separate init-variant packages under `contrib/artix/openi2pd-openrc/`,
`contrib/artix/openi2pd-runit/`, `contrib/artix/openi2pd-s6/` and
`contrib/artix/openi2pd-dinit/`, each with `PKGBUILD`, `.SRCINFO` and
README. Artix does not require systemd or `libsystemd` as PID 1; each base
package builds with `I2PD_SERVICE_MANAGER=none` and installs no service,
and the selected init package installs only its own init files from the
same release archive. The base package ships
`/usr/lib/sysusers.d/i2pd.conf` and
`/usr/lib/tmpfiles.d/i2pd.conf` and depends on the official Artix
`esysusers` and `etmpfiles` packages (verified in the Artix package
repository); their pacman hooks create the `i2pd` account and private
directories without systemd.

The stable recipe targets the published 4.3.1 release source archive; the
checked-in recipe and digest carry the verified 4.3.1 archive from the
post-publication metadata update. Use the Git variant to package a reviewed
commit from `main`. Install one init package alongside the router.
The project does not operate a binary repository. See the
[Pacman guide](PACMAN.md) for the common package checks.

## Names, conflicts and Artix conventions

The OpenI2Pd packaging uses `openi2pd` package names with `provides` and
`conflicts` fields against the upstream naming. The current Artix archive
convention uses a base package named `i2pd` with init packages
`i2pd-{openrc,runit,s6,dinit}` and `init-i2pd` provide/conflict markers.
The OpenI2Pd recipes keep the `openi2pd` names and declare conflicts and
provides so pacman cannot install OpenI2Pd and upstream `i2pd` (or two init
variants) over the same `/usr/bin/i2pd`, `/etc/i2pd` and service paths.
The exact `provides=()`/`conflicts=()` values, including any
`init-i2pd` compatibility marker, are defined in each checked-in
`PKGBUILD`; do not assume a package is interchangeable with the upstream
Artix package beyond those declared fields.

Preserved installed identifiers remain:

- binaries `i2pd`, `i2pd-tui`, native tools and `i2pdctl`;
- configuration `/etc/i2pd`, state `/var/lib/i2pd`, runtime `/run/i2pd`,
  logs `/var/log/i2pd`, certificates/shared data `/usr/share/i2pd`;
- account/group `i2pd` and service name `i2pd`;
- the `/etc/openi2pd` alternative is not introduced.

The package set follows the shared payload split: daemon/configuration/
certificates/man page/licenses, `i2pd-tui` client/desktop assets with no
service, auxiliary tools/`i2pdctl` with man pages, filtered documentation/
branding (canonical icons follow the [brand guidelines](../design/BRAND-GUIDELINES.md)), plus one init-variant package. The base recipes set
`options=('!debug')` so no implicit `-debug` package is emitted, and map
`${srcdir}` to `/usr/src/openi2pd` in `CFLAGS` and `CXXFLAGS` with
`-ffile-prefix-map`, `-fdebug-prefix-map` and `-fmacro-prefix-map`; the
validation helper rejects payloads that still embed the temporary build
path. The TUI is never a service. The base package must not install or
enable a service itself; the selected init variant owns the service
definition for its init system.

## Init-specific integration

Artix uses a different service layout for each init system. The variant
packages must install the correct files and must not depend on systemd or
`libsystemd` unless the selected init's own packages require compatible
libraries.

| Init | Files and commands | Enable/start/stop |
|---|---|---|
| OpenRC | `/etc/init.d/i2pd` and `/etc/conf.d/i2pd` (from `contrib/openrc/` conventions) | `rc-update add i2pd default`; `rc-service i2pd start`, `status`, `restart`, `stop` |
| runit | `/etc/runit/sv/i2pd/` service directory with `run`, `finish`, `log/` | Link into the active `runsvdir` service directory (commonly `/run/runit/service` or `/etc/runit/runsvdir/default`); `sv start i2pd`, `sv status i2pd`, `sv stop i2pd` |
| s6 | `/etc/s6/sv/i2pd/` s6-rc source definition from `contrib/s6-rc/source/i2pd` (not a live supervision directory) | Build/install the s6-rc database with Artix `s6-base` tooling; `s6-svc`/`s6-svstat` or `s6-rc` service actions |
| dinit | `/etc/dinit.d/i2pd` service description based on `contrib/dinit/i2pd` (dinit 0.19+ for `restart = on-failure`) | `dinitctl enable i2pd`; `dinitctl start i2pd`, `dinitctl status i2pd`, `dinitctl stop i2pd` |

The exact Artix paths, service enable commands and package file ownership
must be verified against the installed packages in a clean Artix VM; they
are documented here from the maintained `contrib/` definitions and
distribution conventions, not from a successful run. The OpenRC package
uses `/usr/bin/openrc-run` as its interpreter and installs
`/etc/conf.d/i2pd` as a backup file. The runit package installs
`/etc/runit/sv/i2pd/` without creating an active service link. Every init
variant preserves the foreground-mode contract (`daemon` disabled,
`--foreground`/`--service`), the `i2pd` account, the stop signals and the
600-second transit drain plus 60-second shutdown margin documented in
[Init systems](INIT-SYSTEMS.md) and
[Service management](../service-management.md). OpenRC defaults to a
prompt `SIGTERM` stop and can opt into `SIGINT` with `retry=SIGINT/660`;
runit has no `down-signal`/timeout file and uses `SIGTERM` (send `SIGINT`
manually for the drain); s6/s6-rc use `down-signal` `INT` and
`timeout-kill` `660000`; dinit uses `term-signal = INT` and
`stop-timeout = 660`.

`contrib/dinit/i2pd`, its README and the
`contrib/artix/openi2pd-dinit/PKGBUILD` all require dinit 0.19 because
`restart = on-failure` was added there. The `openi2pd-s6` package installs
the s6-rc source definition under
`/etc/s6/sv/i2pd`; no live supervision directory is created and no service
starts automatically.

## Accounts, directories and configuration

On Artix without systemd, the base package declares
`/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf` and
depends on Artix `esysusers` and `etmpfiles`; those hooks create the `i2pd`
account and the private
`/var/lib/i2pd`, `/run/i2pd` and `/var/log/i2pd` directories (`0700`,
`i2pd:i2pd`) without systemd. The init runscripts also create the paths
they own as documented in the contrib definitions. Verify the account,
group and directory ownership/modes in the target VM before starting the
service; do not assume systemd `StateDirectory`/`sysusers`/`tmpfiles`.
State and logs remain outside package ownership; running `pacman -R` must
not delete router keys or state. `/var/lib/i2pd` and `/run/i2pd` are not
package payload in the base split.

Configuration is installed under `/etc/i2pd` with `backup=()` entries so
pacman handles `.pacnew`/`.pacsave` as described in
[Pacman package contract](PACMAN.md). `/etc/i2pd/subscriptions.txt` is a
packaged sample; the daemon's live subscription path comes from the data
directory configuration (`addressbook.subscriptions`). The package does
not enable or start the router automatically; the operator enables the
chosen init explicitly after reviewing configuration and account
ownership. Do not install two init variants at once; declare conflicts
between them and remove the old variant before switching init systems.

## Build and local validation commands

Build and check packages in a disposable Artix environment.

```sh
sudo pacman -S --needed base-devel namcap devtools
cd contrib/artix/openi2pd
makepkg --syncdeps --cleanbuild
makepkg --printsrcinfo > .SRCINFO
namcap PKGBUILD
namcap ./*.pkg.tar.zst
```

Build each init variant with its own `PKGBUILD`/`.SRCINFO` and validate in
a clean Artix chroot/VM for the matching init (`artix-chroot` or the
`devtools`/`makechrootpkg` workflow configured for the Artix repository).
Install local archives with `sudo pacman -U`, inspect with `pacman -Ql`/
`pacman -Qkk`, then start the service through the selected init only. Do
not enable or start a different init's service. For
[4.3.1 downloads](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1),
keep the same prefix on every package in the transaction. Choose
`artix-openrc-`, `artix-runit-`, `artix-s6-` or `artix-dinit-` to match
your host. The following example uses locally built OpenRC packages.

```sh
sudo pacman -U ./openi2pd-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-openrc-4.3.1-1-any.pkg.tar.zst
sudo rc-update add i2pd default
sudo rc-service i2pd start
sudo rc-service i2pd status
sudo rc-service i2pd stop
```

Replace `openi2pd-openrc` and the commands with the runit, s6 or dinit
variant for that test. Exact package filenames come from
`makepkg --packagelist`; published 4.3.1 filenames use 4.3.1 and match the
verified source archive digest.

## Validation status and limits

The manual `arch-artix.yml` workflow is prepared with Artix
OpenRC/runit/s6/dinit container jobs plus the `openi2pd-git` git-snapshot
rows: it renders the checked-in `PKGBUILD` sets against a deterministic
source archive, builds them with `makepkg`, runs namcap, inspects metadata,
compares generated/checked-in `.SRCINFO`, verifies the built package names
against the `.SRCINFO` pkgname list (rejecting missing or extra packages
such as an implicit `-debug` archive), extracts payloads to reject embedded
build paths, exercises pacman install/reinstall/upgrade/remove and checks
init-service files statically for each init. Namcap `E:` diagnostics fail
the row; per-package `W:` warnings are counted against
`NAMCAP_MAX_WARNINGS` (default 0), and `contrib/ci/arch-build-test.sh
--self-test` exercises the helper predicates. Official Artix/Arch container images set pacman `NoExtract`
rules for `/usr/share/doc`, `/usr/share/man` and `/usr/share/info`, so the
helper validates those package-owned paths through pacman's file lists
while checking other installed payload on disk. Each row builds and tests
the base package, then builds a dotted-pkgrel upgrade package with
`--nocheck` and `BUILD_TESTING=OFF` (same installed payload, only pacman
upgrade behavior retested). The container budget is 4.5 hours (5-hour job)
so the two LTO compiles finish under contention, and package installation
retries transient mirror/download failures with bounded backoff. The git
recipe render substitutes the archived top directory
and a static product `pkgver()` without changing its checked-in VCS pin. It
never starts an init system or service and never publishes packages.
Historical manual run `51612639313` on `79cf34a95` passed all Artix OpenRC,
runit, s6 and dinit stable/git rows through `makepkg`,
`.SRCINFO` comparison, install/reinstall, dotted-pkgrel upgrade,
remove/purge, account/directory checks and static init assets; its namcap
step only logged output without enforcing `E:` diagnostics or the package
set, so it does not validate the stricter helper or corrected recipes on
this revision. [Run 52054829482](https://github.com/daviduhden/openi2pd/actions/runs/52054829482)
passed the eight Artix container rows with the stricter checks on
`083c2f235`. The published 4.3.1 exact-SHA campaign passed the strict Artix container
checks on `ee73c813d` in
[run 53281992091](https://github.com/daviduhden/openi2pd/actions/runs/53281992091);
the post-publication recipe validation
[run 53321324171](https://github.com/daviduhden/openi2pd/actions/runs/53321324171)
passed on `942358557` after a transient `test-clientcontext-registry`
port-bind failure in `53303844522` (fresh dispatch; clean-chroot skipped).
The historical 4.3.0
[run 53075127925](https://github.com/daviduhden/openi2pd/actions/runs/53075127925)
passed on `089cd1795`, and its post-publication validation
[run 53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079)
passed on `4aed8768c`.
The `perl-packaging-inventory` and
`update-packaging-metadata.pl --check` contracts validate Artix metadata,
versioned `depends`/`provides`, TUI `hicolor-icon-theme` and `.SRCINFO`
pairing, and the packaging service-contract job shell-checks every
`PKGBUILD`.

Actual `rc-service`, `sv`, s6/s6-rc and dinit service start/stop/restart,
booted-host account/directory management and rollback behavior across init
packages remain **Pending CI** in the [compatibility matrix](COMPATIBILITY.md).
The `esysusers`/`etmpfiles` dependency names are verified in the official
Artix repository metadata; if a future image lacks them the container
helper records `esysusers_etmpfiles=unavailable-on-this-distribution`
rather than inventing an alternative package. Namcap cannot observe pacman
hooks or data-only split relationships, so its exact "dependency included,
but may not be needed" warnings for `esysusers`/`etmpfiles` and for the
known TUI/init service package dependency names are classified as known
false positives; all other warnings remain bound by the zero warning
budget. The runit package depends on `bash` for its `/bin/sh` scripts. No Artix repository or AUR
submission exists; package-name conflict/provide metadata was exercised by
the passed pacman lifecycle tests, while booted rollback remains pending.
