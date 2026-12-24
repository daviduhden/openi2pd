<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/FEDORA.

Documents the maintained Fedora RPM packaging, its package set and
operating instructions.

-->

# Fedora RPM packages

The RPM recipes in [`contrib/rpm`](../../contrib/rpm) provide a Fedora package
set for openi2pd 4.1.0. They target Fedora 44, Fedora 45 and Rawhide and use
the distribution CMake/Ninja macros rather than invoking a generator
directly. The stable spec is
[`i2pd.spec`](../../contrib/rpm/i2pd.spec); the rolling snapshot spec is
[`i2pd-git.spec`](../../contrib/rpm/i2pd-git.spec).

Manual run `51612645099` on `79cf34a95` validated the Fedora 44, 45 and
Rawhide RPM builds, 211 selected `%check` tests (203 passed + 8 capability
skips; no clean-group rerun), rpmlint, payload/checksum
inspection, the Fedora Mock rebuild and SELinux policy compilation. The
opt-in Cloud VM and bootc/Atomic VM validation jobs were skipped, so RPM
installation into a persistent Fedora VM, systemd service lifecycle,
upgrade behavior and SELinux enforcing-mode operation remain **Pending CI**;
no Fedora repository, COPR project or release RPM assets are published. See the
[packaging overview](README.md), [compatibility matrix](COMPATIBILITY.md),
[reproducibility notes](REPRODUCIBILITY.md),
[init systems](INIT-SYSTEMS.md) and [SELinux policy](SELINUX.md).

## Package set

The package is intentionally split by user-facing function. The daemon is
still named `i2pd`, the TUI `i2pd-tui`, the auxiliary tools `i2pd-tools`,
the SELinux policy `i2pd-selinux` and the documentation `i2pd-doc`.

| Package | Contents |
|---|---|
| `i2pd` | Router daemon, systemd unit, sysusers/tmpfiles snippets, sample configuration, read-only certificates, logrotate fragment, `i2pd(1)` manual page, README, changelog and license notices |
| `i2pd-tui` | Interactive ncurses `i2pd-tui`, desktop launcher, icons, `i2pd-tui(1)` manual page and license |
| `i2pd-tools` | Native auxiliary tools, `i2pdctl`, their manual pages, tools README and tools license; does not depend on the router package |
| `i2pd-selinux` | Noarch SELinux targeted policy module, policy development interface, `SELINUX.md` notes and license; requires `i2pd` and `selinux-policy-targeted` |
| `i2pd-doc` | Noarch filtered project documentation tree, branding assets and documentation license; does not depend on the router daemon |

There is no `i2pd-libs` or `i2pd-devel` subpackage: the RPM build configures
`WITH_LIBRARY=OFF`, so only internal archives are used and no public library
ABI is installed. There is no separate snark package either; the BitTorrent
engine is integrated into the router. The rolling `i2pd-git` spec mirrors the
split as
`i2pd-git-tui`, `i2pd-git-tools`, `i2pd-git-selinux` and `i2pd-git-doc`, and
conflicts with the stable `i2pd` package set.

### Preserved technical identifiers

The product identity is openi2pd, but the package, binary, service and
on-disk identifiers remain the established `i2pd` names:

- binaries and service: `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd.service`
- usernames and groups: `i2pd`
- directories: `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd`,
  `/usr/share/i2pd`
- journal identifier: `SyslogIdentifier=open-i2pd`

The proposed alternative `/etc/openi2pd`, `/var/lib/openi2pd` and
`/var/log/openi2pd` paths were intentionally **not** introduced. Project
policy preserves configuration, data and service identifiers so existing
4.0.0/4.1.0 installations remain upgrade-compatible; renaming persisted
paths or unit names requires a separate migration design. The product name
`openi2pd` remains visible in documentation, desktop integration and the
branding assets.

## Build the packages

### Prerequisites

On a Fedora host, install the packaging tools and either use Mock or a local
`rpmbuild` tree:

```sh
sudo dnf install mock rpmdevtools
rpmdev-setuptree
```

The stable spec consumes the verified 4.1.0 release source asset
(`openi2pd-4.1.0-source.tar.gz`) and verifies its SHA-256 file
(`source.sha256`) in `%prep`; the rolling spec requires the full reviewed
`git_hash` value. The published v4.1.0 source archive predates the current
`contrib/selinux` policy and `docs/packaging/SELINUX.md`; the stable and git
`%prep` blocks explicitly fail with a clear diagnostic when those files are
absent, rather than silently dropping `i2pd-selinux`. Do not invent a new
release or checksum: official stable builds require a future release asset
that contains these files, while manual pre-release CI uses a deterministic
current-commit archive with a temporary checksum manifest.
[`contrib/rpm/README.md`](../../contrib/rpm/README.md) is the
authoritative procedure for placing the source, selecting Fedora 44/45/Rawhide
and passing the rolling hash. Both specs use `%autosetup`, the CMake/Ninja
`%cmake`/`%cmake_build`/`%cmake_install` flow, `RelWithDebInfo` builds with
debuginfo/debugsource extraction, and a `%check` step that runs the offline
CTest `unit` label with a 300-second timeout and `--no-tests=error`
(`%ctest --output-on-failure --no-tests=error --timeout 300 -L unit`) after
building the test targets. Fedora's default crypto policy sets
`rh-allow-sha1-signatures = no`, while the legacy DSA-SHA1 interoperability
fixtures require provider SHA-1 signing; the specs create a temporary OpenSSL
configuration that includes `/etc/ssl/openssl.cnf` and sets
`[evp_properties] rh-allow-sha1-signatures = yes`, exported as
`OPENSSL_CONF` only for `%check` and removed on exit. Runtime use of legacy
DSA-SHA1 identities under the default policy requires an equivalent operator
opt-in (`OPENSSL_CONF` or `update-crypto-policies --set LEGACY`); the package
does not override the system crypto policy. The stable `%prep` verifies
the archive from the directory of `%{SOURCE0}` (avoiding the deprecated
`%{_sourcedir}` macro), and `contrib/rpm/i2pd.rpmlintrc` documents the
intentional non-owned `/var/log/i2pd` logrotate target passed via
`--rpmlintrc`. Package summaries and descriptions avoid technical terms that
older rpmlint dictionaries flag, because newer rpmlint treats unused
spelling filters as errors. Both the RPM and Mock jobs allow enough
wall-clock time for concurrent LTO builds. A direct
`rpmbuild` needs the spec's versioned BuildRequires, including GCC 13+,
CMake 3.24+, Ninja, Boost 1.81+ with Fedora's separate
`boost-json`/`boost-url`, OpenSSL 3.0.2+, MiniUPnPc 2.2.6+, ncurses,
systemd-rpm-macros and the SELinux policy development tools; Mock installs
them in the target chroot.

Place the verified `openi2pd-4.1.0-source.tar.gz` tarball and `source.sha256`
beside each other in the source directory used by Mock or `rpmbuild`; `%prep`
runs `sha256sum -c source.sha256` from the directory of `%{SOURCE0}` before
`%autosetup`. Build with Mock against
the target release:

```sh
mock -r fedora-44-x86_64 --buildsrpm --spec contrib/rpm/i2pd.spec \
  --sources /path/to/verified/sources
mock -r fedora-44-x86_64 --rebuild \
  /path/to/results/i2pd-4.1.0-1.fc44.src.rpm
```

Repeat with `fedora-45-x86_64` or `fedora-rawhide-x86_64` as needed. A direct
local build is also possible after placing the spec, tarball and checksum in
the `rpmbuild` tree as described in `contrib/rpm/README.md`:

```sh
rpmbuild -ba ~/rpmbuild/SPECS/i2pd.spec
```

For the rolling package, the reviewed main commit must match the source
archive and the `git_hash` macro; do not substitute a moving branch name:

```sh
rpmbuild --define "git_hash <full-reviewed-main-sha>" \
  -ba contrib/rpm/i2pd-git.spec
```

`i2pd` and `i2pd-git` conflict; install only one of them.

Manual CI pre-release validation may build a deterministic source archive
from the current `main` commit and use that archive as the RPM build input.
That validation archive is separate from the release recipe: the stable
[`i2pd.spec`](../../contrib/rpm/i2pd.spec) `Source0` continues to point to the
published release source asset (`openi2pd-<version>-source.tar.gz`), and
`contrib/rpm/source.sha256` pins and verifies that published asset in
`%prep`. A pre-release validation archive therefore does not replace or
re-point `Source0` or the published checksum file.

## Install, upgrade and remove

No Fedora package repository is configured by this repository. Install the
RPMs built above as a local DNF transaction, for example:

```sh
sudo dnf install ./i2pd-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tui-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tools-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-doc-4.1.0-1.fc44.noarch.rpm
```

On an SELinux-enabled host the package set's rich dependency pulls in
`i2pd-selinux`; it can also be installed explicitly:

```sh
sudo dnf install ./i2pd-selinux-4.1.0-1.fc44.noarch.rpm
```

Container base images and other environments without SELinux policy base
packages do not pull the policy subpackage through the rich dependency. That
keeps minimal container installs free of unused policy dependencies; the
policy can still be installed explicitly where required.

Upgrade from local builds with:

```sh
sudo dnf upgrade ./i2pd-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tui-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tools-4.1.0-1.fc44.x86_64.rpm
```

Remove a local installation with:

```sh
sudo dnf remove i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc
```

The installation does not start the service automatically. The account and
directories are declarative: `/usr/lib/sysusers.d/i2pd.conf` creates the
`i2pd` system account (using Fedora's native sysusers handling) and
`/usr/lib/tmpfiles.d/i2pd.conf` creates `/var/lib/i2pd`, `/run/i2pd` and
`/var/log/i2pd` with mode `0700` and owner `i2pd:i2pd`; the scripts do not run
an imperative `useradd` or `groupadd`. CMake installs these basenames as
`i2pd.conf`; the RPM spec/file lists and `%tmpfiles_create i2pd.conf` match
that name. The package payload deliberately contains no files or symlinks
under `/var`, including no `/var` SELinux ghost entry. State, keys, netDb,
torrent data and logs therefore remain outside package ownership and survive
upgrades and rollback; remove them manually after backing them up if a full
purge is intended.

Configuration files are marked with `%config(noreplace)` where appropriate,
so local edits in `/etc/i2pd` survive package upgrades; RPM may leave a
`.rpmnew` file when the packaged default changes. Review the diff before
replacing local configuration.

## Service operation

The unit name is `i2pd.service`. The packaged systemd unit runs the daemon in
the foreground as the unprivileged `i2pd` account with
`StateDirectory=i2pd`, `RuntimeDirectory=i2pd` and `LogsDirectory=i2pd`.
`Type=exec` means that starting the unit confirms process execution, not
router readiness or network join. The unit uses `SIGINT` with
`KillMode=mixed` and `TimeoutStopSec=660`; a normal stop drains transit
tunnels for up to 600 seconds and leaves 60 seconds for ordered cleanup.

Enable and inspect the service explicitly:

```sh
systemctl is-enabled i2pd
sudo systemctl enable --now i2pd
systemctl status i2pd
journalctl -u i2pd -f
```

By default `systemctl is-enabled i2pd` reports that the unit is not enabled;
a local systemd preset can override the default, so check before enabling it
explicitly. Installation leaves an inactive service inactive; an upgrade of an
already-active service may restart it through the systemd macros and waits for
the same stop/drain budget. The packaged unit logs to the
journal with the frozen compatibility identifier `SyslogIdentifier=open-i2pd`.
To enable a file log, edit a systemd drop-in for `i2pd.service` and override
`ExecStart` to remove or replace `--log=stdout`, then set `log = file` and
`logfile = /var/log/i2pd/i2pd.log` in `/etc/i2pd/i2pd.conf`. Isolated logging
(`privsep.log`) requires `log = file` or `log = syslog`; foreground/stdout is
rejected. The packaged `/etc/logrotate.d/i2pd` uses `copytruncate` for the
opt-in file log and is a no-op when logging goes to the journal.

Reload tunnel configuration and stop or restart with:

```sh
sudo systemctl reload i2pd
sudo systemctl stop i2pd
sudo systemctl restart i2pd
```

An upgrade or restart can wait for the drain budget; plan maintenance windows
and do not shorten the stop timeout or send `SIGKILL` while writes may be in
flight. See [Service management](../service-management.md) for signal,
restart and exit-status semantics.

## TUI and SELinux

The TUI is an interactive client, not a service. Its local socket is mode
`0600` and peer-checked against the daemon account, so run it as the `i2pd`
service user or configure matching socket ownership:

```sh
sudo -u i2pd i2pd-tui --service
```

On an enforcing host, verify the policy installation and labels:

```sh
getenforce
rpm -q i2pd-selinux
sudo semodule -l | grep openi2pd
ls -Z /usr/bin/i2pd /usr/bin/i2pd-tui /etc/i2pd /var/lib/i2pd \
  /run/i2pd /var/log/i2pd
getsebool -a | grep openi2pd
sudo semanage port -l | grep -E 'openi2pd|i2pd'
```

`getenforce` should report `Enforcing` on a host that uses SELinux
enforcement. Fedora base policies may already label `4444/tcp` as
`kerberos_port_t` or `4447/tcp` as `jboss_management_port_t`; the package
scriptlet warns and leaves those existing non-reserved labels unchanged, so
move i2pd's HTTP/SOCKS ports or relabel them explicitly with `semanage port`.
The policy design, type/port tables and booleans are documented in
[SELinux policy](SELINUX.md). Do not disable enforcement, set permissive
domains, mark domains unconfined, add `dontaudit` rules or use `audit2allow`
to make local AVCs disappear; correct labels, booleans, ports or paths
instead.

## Troubleshooting

### SELinux denials

Inspect recent denials with:

```sh
sudo ausearch -m AVC -ts recent
sudo ausearch -m USER_AVC -ts recent
```

Check that `i2pd-selinux` is installed, that the service is running in the
expected domain, and that the booleans match the intended ports and syslog or
UPnP use. For custom directories, add a persistent file-context rule with
`semanage fcontext` and apply it with `restorecon`; never use `chcon`. For
custom service ports, add a SELinux port label with `semanage port`. See
[SELinux policy](SELINUX.md) for the supported types, port types and
booleans.

### Permissions and directories

The runtime directories must be owned by `i2pd:i2pd` with mode `0700`:

```sh
ls -ldZ /var/lib/i2pd /run/i2pd /var/log/i2pd
sudo systemd-tmpfiles --create /usr/lib/tmpfiles.d/i2pd.conf
```

The service runs with an empty capability bounding set and `UMask=0077`.
`ProtectSystem=strict`, `ProtectHome=yes` and `PrivateTmp=yes` are enabled.
If `datadir`, `pidfile`, a TUI socket or a log path is moved outside
`/var/lib/i2pd`, `/run/i2pd` and `/var/log/i2pd`, add a persistent systemd
drop-in with the required `ReadWritePaths=` and keep the TUI socket out of
`/tmp`, which is private to the service. The same custom path also needs a
SELinux file context and directory ownership for `i2pd`.

### Ports and firewall

The router listens for incoming NTCP2/SSU2 traffic on a random port in the
`9111-30776` range by default (or on the configured `port`). Client services
use their configured ports; common defaults include HTTP proxy `4444`, SOCKS
proxy `4447`, SAM `7656`, BOB `2827`, I2CP `7654`, I2PControl `7650` and SAM
UDP `7655`. Open only the transport ports and client services you actually
need in the host firewall. The packaged unit drops all capabilities, so
binding a privileged port below 1024 requires an explicit drop-in adding
`CAP_NET_BIND_SERVICE` to both `CapabilityBoundingSet` and
`AmbientCapabilities` in addition to a matching SELinux port label.

### Upgrade drain and file-log rotation

If `systemctl stop` or an upgrade appears to wait, it is usually the intended
graceful transit-tunnel drain. Check the journal before forcing a kill, and
allow the full 660-second budget. For an opt-in file log, remember that
`copytruncate` rotation does not recreate the inode; check ownership,
permissions and SELinux labels after enabling it, and use the documented log
worker behavior rather than deleting the file while the router is active.

### Build and source issues

Fedora 44, 45 and Rawhide provide the C++23 compiler, Boost.JSON/Boost.URL
and CMake floor used by the project. Older RHEL 9 packages do not provide
GCC 13 and Boost 1.81 and are not supported by these specs without a separate
toolset path and `-DWITH_TORRENTS=OFF`; see
[Dependencies](../dependencies.md). If a build cannot find Boost JSON/URL on
Fedora, verify that the spec's unconditional Fedora Boost dependency guard is
active; the source build requires both compiled libraries.

## Validation status

The spec files, subpackage split, declarative account/directory handling,
test check, SELinux policy and documentation are maintained statically.
Historical manual CI run `51612645099` on `79cf34a95` passed the Fedora 44/45/Rawhide
RPM builds, 211 selected tests in each `%check` (203 passed + 8 capability skips; no clean-group rerun), rpmlint, Mock rebuild and
SELinux policy compile; the Cloud VM and bootc/Atomic VM jobs were skipped
by default. No local `rpmbuild`, Mock, `dnf`, systemd service start or
SELinux enforcing run has been performed; VM installation, service
lifecycle, upgrade and enforcing-mode behavior remain pending.

Historical manual run `51415543068` (Fedora RPM and Atomic validation) did
not complete successfully. Recorded failures were the missing RPM
`pkgconfig(systemd)` build dependency, the SELinux policy `portcon` module
compile error, the Mock rebuild timeout/exit 137, and the Fedora Atomic
validation lane lacking `/dev/kvm` on the hosted runner; the Fedora Cloud VM
was not independently validated because the earlier build lanes failed.
Static corrections now add explicit `pkgconfig(systemd)` (provided by the
Fedora `systemd` package for `%{?selinux_requires}`) and `systemd-devel`
headers plus policycoreutils/desktop-file tooling, replace tunable
`logging_send_syslog_msg` attribute assignment with direct AF_UNIX syslog
rules, remove
`portcon` statements from the loadable module and apply/remove the default
port labels idempotently from the `i2pd-selinux` scriptlet using `semanage
port` when SELinux is enabled, preserve the `%selinux_modules_install`
failure status, avoid destructive source-tree `bzip2` and duplicate
port-label definitions, and make the VM jobs explicit opt-in with a runner
capability report, derived Cloud boot timeouts and an opt-in Atomic TCG
fallback. The Mock job has a larger timeout and captures container/build
logs with an explicit no-RPMs diagnostic. These corrections are not
validated until a fresh manual run passes on the corrected revision. Runs
`51415543679` (Homebrew) and the service-contract and Agent Skills
inventory lanes are tracked in [CI policy](../ci.md) separately. Do
not claim Fedora package build, install, SELinux enforcing, service or
upgrade validation.

The spec files also received static alignment for `%tmpfiles_create
i2pd.conf`, `%{sysusersdir}/i2pd.conf`/`i2pd.conf` tmpfiles file lists,
explicit systemd scriptlet `Requires`, `desktop-file-validate` in `%check`,
`perl-interpreter`, `%{?_isa}`/`hicolor-icon-theme`, subpackage conflicts and
co-owned docdirs, tools `LICENSE.openi2pd`/`NOTICE`, `Requires(post)` for
SELinux policy tooling, `%config(noreplace)` for the tunnel README,
`--no-tests=error`, and no `/var` ghost payload. The stable and git specs'
`Version`/`Release` scheme and the `i2pd-git` snapshot versioning caveat
remain a local convention coordinated with the metadata updater, not a
Fedora submission versioning claim. The prebuilt static RPM
(`contrib/static/i2pd.spec`) is not a Fedora policy-compliance claim: it is
untested, its bundled-component notices now include Boost.Container and its
license field aggregates bundled licenses, and static packages may omit
SELinux/AppArmor policy (pending decision rather than security parity). No
`/usr/local` or `/usr/etc` paths belong in the package; configuration lives
under `/etc/i2pd` and state under `/var`.

The published 4.1.0 binaries remain the validated release artifacts
recorded in the [4.1.0 readiness register](../release/4.1.0-readiness.md).
