<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/APPARMOR.

Documents the AppArmor profiles for the router and TUI, their path
model, worker re-exec limitation, local includes and validation limits.
-->

# AppArmor profiles

AppArmor profiles are maintained under [`contrib/apparmor/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/apparmor):

- [`usr.bin.i2pd`](https://github.com/daviduhden/openi2pd/blob/main/contrib/apparmor/usr.bin.i2pd) — the router daemon
  profile, installed as `/etc/apparmor.d/usr.bin.i2pd`.
- [`usr.bin.i2pd-tui`](https://github.com/daviduhden/openi2pd/blob/main/contrib/apparmor/usr.bin.i2pd-tui) — the
  interactive TUI client profile, shipped by the Debian/Devuan/Ubuntu
  `i2pd-tui` package as `/etc/apparmor.d/usr.bin.i2pd-tui` and installed by
  CMake when `I2PD_INSTALL_APPARMOR=ON` and the TUI is built.
- [`docker-i2pd`](https://github.com/daviduhden/openi2pd/blob/main/contrib/apparmor/docker-i2pd) — a container sample
  profile for the image built from `contrib/docker/`, not installed by
  CMake or the Debian package.

The profiles still need testing on a kernel with AppArmor enforcement
enabled. The `apparmor_parser -Q -T` syntax check cannot demonstrate
that the router or TUI can start and run in enforcing mode.

## Router profile and path model

The router profile attaches by executable path to
`/{usr/,}bin/i2pd`; it therefore confines the daemon started by systemd,
SysVinit, OpenRC, runit, s6 or manually, not only one service manager. The
profile currently permits:

| Path or resource | Access | Rationale |
|---|---|---|
| `/`, `/var/`, `/var/lib/`, `/var/log/` | read-only directory rules | Narrow ancestor traversal needed for secure file open/log creation; no recursive or write rule. |
| `/etc/i2pd/**` | read-only | Router and tunnel configuration; the daemon never rewrites its own policy. |
| `/var/lib/i2pd/` and `/var/lib/i2pd/**` | read, write and file locking (`rwk`) | Keys, netDb, profiles, torrent state, default TUI socket and lock files; this is the packaged `StateDirectory`. |
| `/var/log/i2pd/` and `/var/log/i2pd/**` | read/write | Opt-in `log = file` sink and log directory operations; logrotate compatibility uses the directory rule. |
| `/{var/,}run/i2pd/`, `/{var/,}run/i2pd/i2pd.pid` | read/write/lock | Runtime directory, PID file and local sockets. Both path spellings are listed because `/var/run` is often a symlink to `/run`. |
| `/{var/,}run/i2pd/*.sock` | read/write | Local TUI/torrent IPC and I2PControl sockets when configured under the runtime directory. |
| `/{usr/,}bin/i2pd` | `mixr` | The privilege-separation workers re-exec the same binary; `m` is required for executable mapping and `ix` inherits the profile. `mr` would deny the exec; the rule must remain anchored to the executable path. |
| `@{system_share_dirs}/i2pd/**` | read-only | Packaged reseed and family certificates. |
| `owner @{HOME}/.i2pd/`, `owner @{HOME}/.i2pd/**` | read/write/lock | Only when started outside the service account by the owner of that tree; owner-conditional rules keep other accounts out. |
| `<abstractions/base>`, `<abstractions/openssl>`, `<abstractions/ssl_certs>`, `<abstractions/nameservice>` | included | Standard libraries, providers, CA trust-store views and resolver configuration. |

`flags=(attach_disconnected)` keeps the profile attached when the
executable path cannot be resolved from the process root (for example
after a chroot or mount-namespace setup and during worker re-exec). Without
that flag such a process could escape confinement. It is a compatibility
flag for disconnected paths, not a reason to add broad wildcard rules;
narrow path rules and the local include remain the confinement boundary.
`deny` rules are not used to broaden access; custom paths belong in the
local include or a reviewed site profile. A custom `datadir`, `pidfile`,
TUI socket directory, log path, tunnel directory or address-book directory
needs a matching AppArmor rule, systemd `ReadWritePaths=` and directory
ownership for `i2pd`. Keep the TUI socket out of `/tmp` because the packaged
systemd unit sets `PrivateTmp=yes`.

The TUI profile attaches to `/{usr/,}bin/i2pd-tui` with
`flags=(attach_disconnected)` and allows terminal I/O (`/dev/tty`,
`/dev/tty[0-9]*`, `/dev/pts/[0-9]*`), terminfo lookups under `/etc`,
`/lib` and `/usr/*/terminfo`, read-only `/etc/i2pd` configuration,
owner-scoped normal-user defaults `owner @{HOME}/.i2pd/i2pd.conf r` and
`owner @{HOME}/.i2pd/i2pd-tui.sock rw`, and exactly the default system
pathname TUI sockets `/var/lib/i2pd/i2pd-tui.sock` and
`/{var/,}run/i2pd/i2pd-tui.sock`; it has no inet/inet6 network rules and no
write access to router state, keys, netDb, torrents or logs.

The TUI can save preferences and key bindings in the owner's home directory.
The profile allows read access to that directory for synchronization and
read/write access to the owner's `.openi2pd-tui.conf`, `.openi2pd-tui.keys`
and `.openi2pd-tui.tmp` files. It grants no arbitrary home-directory
import/export access. A configuration file stored inside `/var/lib/i2pd`
is deliberately excluded. Pass
`--conf=/etc/i2pd/i2pd.conf` or add a narrow local rule. Custom socket or
terminal paths belong in `#include if exists
<local/usr.bin.i2pd-tui>`. Do not replace the TUI profile with an
unconfined rule if a path needs adjustment.

The optional `i2pd-mail` and `i2pd-irc` binaries have no dedicated profiles
in this package. Run them under the interactive user's local policy. Keep
the router and TUI profiles separate from client storage and network access.

## Privilege-separation worker limitation

The optional worker processes are created by `fork`/`exec` of the same
`/usr/bin/i2pd` binary. AppArmor selects a profile by executable path, so
without daemon hats/profile transitions all workers inherit the router
profile (`mixr`/`ix`). The router profile therefore confines the process
tree to the daemon's path set, but it does **not** create separate
per-worker AppArmor profiles for the supervisor, log, storage, network,
signer or reseed-verifier roles. Per-worker file/network separation is
provided by the daemon's existing privilege-separation policy and
capability model, not claimed as complete global separation. Do not
relabel the binary or add a second path just to fake a worker profile;
implementing distinct AppArmor worker transitions would require a daemon
hat or separate executable path design and its own validation.

## Local includes and package integration

The router profile ends with:

```text
#include if exists <local/usr.bin.i2pd>
```

Add site-specific paths in `/etc/apparmor.d/local/usr.bin.i2pd` rather than
editing the packaged profile under `/etc/apparmor.d/usr.bin.i2pd`. For
example, if a custom data directory is configured:

```text
/srv/i2pd/data/** rwk,
```

Then reload the profile:

```sh
sudo apparmor_parser -r /etc/apparmor.d/usr.bin.i2pd
sudo aa-status
```

If a systemd drop-in grants `CAP_NET_BIND_SERVICE` for a privileged port,
add a narrow `capability net_bind_service,` rule in the local include as
well; do not switch the profile to complain mode or unconfined.

The Debian, Devuan and Ubuntu packages ship both profiles under
`/etc/apparmor.d` in their respective binary packages (`i2pd` and
`i2pd-tui`). `debian/rules` calls `dh_apparmor --profile-name=usr.bin.i2pd
-pi2pd` and `dh_apparmor --profile-name=usr.bin.i2pd-tui -pi2pd-tui` when
the helper is installed, which creates the local include directories/files
and reloads the profiles. When the helper is absent during a build, the
profile files are still shipped and no reload is attempted. CMake also
installs both profiles under `${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d` when
`I2PD_INSTALL_APPARMOR=ON` is selected explicitly; the CMake option defaults
to `OFF`, and the Debian/Devuan/Ubuntu manifests ship the profiles directly.
AppArmor is optional (`Suggests: apparmor`): on a host without AppArmor or a
running AppArmor service the profile files are present but unenforced; do
not add a hard dependency solely for the profile. Package loading is
syntactically checked and statically contracted in manual CI
(`apparmor_parser -Q -T`); the 4.3.0 AppArmor/reproducibility run
`53075101219` on `089cd1795` passed those checks, as did historical run
`51612724948` on `79cf34a95`, but enforcing-mode validation on a booted host
is still pending.

The container sample `docker-i2pd` uses the `/usr/local/bin/i2pd` and
`/entrypoint.sh` paths and `/home/i2pd/data` storage of
`contrib/docker/Dockerfile`; it is copied and loaded manually for a
container, for example:

```sh
sudo cp contrib/apparmor/docker-i2pd /etc/apparmor.d/docker-i2pd
sudo apparmor_parser -r -W /etc/apparmor.d/docker-i2pd
docker run --security-opt "apparmor=docker-i2pd" ...
sudo aa-status
```

It uses `flags=(attach_disconnected,mediate_deleted)`, includes
`abstractions/ssl_certs`, grants `/home/i2pd/data/ rw` plus the narrow
ancestor directory reads, and denies writes to configuration/tunnel/
certificate paths in the data volume and reads of the append-only log. It is
not installed by CMake or the Debian package.

## Validation and enforcing limits

Syntax-only checks such as `apparmor_parser -Q -T
/etc/apparmor.d/usr.bin.i2pd` are useful for catching malformed profiles in
CI, but they do not prove enforcement. Enforcing validation requires an
AppArmor-enabled kernel with the profile loaded and the service started
through the packaged unit:

```sh
sudo aa-status
cat /proc/self/attr/current
sudo systemctl start i2pd
sudo dmesg | grep -i apparmor
sudo journalctl -k | grep -i apparmor
sudo journalctl -u i2pd
```

Then exercise the router ID/key writes, netDb, file logging, TUI socket
connection, torrent storage and the optional worker roles, and check for
denials (`apparmor="DENIED"` in kernel/audit logs). A denial must be fixed
by narrowing a custom path, adding a specific local rule, or correcting
ownership/mode; it is not acceptable to:

- switch the profile to complain mode or the whole system to unconfined,
- remove or replace the profile with an `unconfined` rule,
- disable AppArmor or boot without enforcement,
- replace `mixr` with `mr` to bypass the re-exec denial,
- give the daemon write access to `/etc/i2pd`, `/usr/share/i2pd` or its own
  executable.

These are explicit non-workarounds; preserve the denial evidence and fix the
policy or configuration.

The manual `apparmor-reproducibility.yml` workflow has an `apparmor` job
that runs `contrib/ci/apparmor-validation.sh` inside Ubuntu 24.04:
`apparmor_parser -Q -T` parses all three profiles in memory-only mode,
checks the anchored `mixr` rule, brace balance, ancestor/TUI/container
rules, no-network/no-permissive/no-complain contracts and records
`enforcement=not-tested-in-container`. The 4.3.0 AppArmor/reproducibility
run `53075101219` on `089cd1795` passed the AppArmor profile parse and
static-contract job; historical run `51612724948` on `79cf34a95` recorded the
earlier pass, and the 4.3.0 packaging run `53075788053` passed service/package
checks including profile parsing. Parser acceptance is syntax and
abstraction-resolution evidence only; it does not prove enforcement or
absence of AVC denials during tunnels/torrents/TUI sessions. No
enforcing-kernel validation, TUI profile enforcement, worker re-exec
enforcement or container profile test has passed. All AppArmor runtime
claims remain **Pending CI tests** in the
[compatibility matrix](COMPATIBILITY.md).
