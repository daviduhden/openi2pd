<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: AppArmor profiles.

Documents the router and TUI profiles, local customization and the
limits of path-based confinement for the native privilege-separation
workers.
-->

# AppArmor profiles for OpenI2Pd

This directory contains the maintained AppArmor profiles for the router
and the interactive TUI client, plus a container sample. The profiles
are shipped and loaded by the Debian/Devuan/Ubuntu packaging when the
AppArmor debhelper tooling is available; the Docker sample is operator-managed
and is not installed by CMake or any package.

The files are:

| File | Installed path | Purpose |
|---|---|---|
| `usr.bin.i2pd` | `/etc/apparmor.d/usr.bin.i2pd` | Router daemon, including workers that re-exec the same binary |
| `usr.bin.i2pd-tui` | `/etc/apparmor.d/usr.bin.i2pd-tui` | Interactive ncurses TUI client |
| `docker-i2pd` | none | Sample for the `contrib/docker` container image |

## Router profile

`profile i2pd /{usr/,}bin/i2pd flags=(attach_disconnected)` confines the
daemon before it switches to the service account and keeps the profile
attached across the optional worker re-exec and disconnected paths. It
uses the distribution `base`, `openssl`, `ssl_certs` and `nameservice`
abstractions and adds narrow path rules for:

- read-only ancestor traversal of `/`, `/var/`, `/var/lib/` and
  `/var/log/` required for secure file open and log creation;
- read-only configuration and tunnel definitions under `/etc/i2pd`;
- read-only packaged certificates under `/usr/share/i2pd` (the
  `/var/lib/i2pd/certificates` compatibility link is covered by the
  data rule);
- the `/var/lib/i2pd/` directory and router keys, netDb, peer profiles,
  torrent payload/resume state, `/var/lib/i2pd/i2pd.lock` and the default
  `i2pd-tui.sock` under `/var/lib/i2pd/**`;
- append/write access to the opt-in `/var/log/i2pd` file and directory;
- `/run/i2pd` runtime state, including `i2pd.pid` and configured
  `*.sock` endpoints, with the `/var/run` spelling for compatibility;
- an anchored `/{usr/,}bin/i2pd mixr` rule (never `mr`) for worker
  re-exec;
- an owner-conditional `~/.i2pd` tree for a manual foreground run;
- site-specific rules from `#include if exists <local/usr.bin.i2pd>`.

The packaged service runs as the unprivileged `i2pd` account, so DAC
and the service manager hardening remain active alongside AppArmor. The
profile itself grants both network access and persistent state writes:
it confines the daemon by path, not by capability role. If a custom drop-in
grants `CAP_NET_BIND_SERVICE` to bind a privileged port, add a narrow
`capability net_bind_service,` rule in `/etc/apparmor.d/local/usr.bin.i2pd`
instead of switching the profile to complain mode or unconfined.

## TUI profile

`profile i2pd-tui /{usr/,}bin/i2pd-tui flags=(attach_disconnected)` is a
separate profile for the separate TUI binary. It allows terminal I/O
(`/dev/tty`, tty and pty devices), terminfo lookups, read-only access to
`/etc/i2pd`, owner-scoped normal-user defaults
`@{HOME}/.i2pd/i2pd.conf r` and `@{HOME}/.i2pd/i2pd-tui.sock rw`, and
exactly the default system TUI socket paths `/var/lib/i2pd/i2pd-tui.sock`
and `/run/i2pd/i2pd-tui.sock` (with the `/var/run` spelling). Pathname
UNIX sockets are mediated through file rules.

The TUI profile has no inet or inet6 network rules, no write access to
the state directory, no arbitrary home-directory import/export access,
and no access to router keys, netDb, torrent files, logs or other state
under `/var/lib/i2pd`. It can read the owner's home directory for
synchronization and update the owner's `.openi2pd-tui.conf`,
`.openi2pd-tui.keys` and `.openi2pd-tui.tmp` files. The optional
`i2pd-mail` and `i2pd-irc` clients have no profiles here.

A configuration file stored inside `/var/lib/i2pd` is
deliberately not covered; pass `--conf=/etc/i2pd/i2pd.conf` (or add a
narrow local rule) when a custom configuration path is required. Custom
socket paths belong in `#include if exists <local/usr.bin.i2pd-tui>`.

## Installing and customizing

The common Debian, Ubuntu and Devuan packages ship both profiles in
`/etc/apparmor.d` and invoke `dh_apparmor` for each package when the
helper is installed. `dh_apparmor` creates
`/etc/apparmor.d/local/usr.bin.i2pd` and
`/etc/apparmor.d/local/usr.bin.i2pd-tui` and adds the reload calls to
the package maintainer scripts. On a host without the AppArmor tooling
the profile files are still shipped, but no reload is attempted. The
profile files are only loaded by a running AppArmor service.

For a manual installation or reload:

```sh
sudo install -m 0644 contrib/apparmor/usr.bin.i2pd /etc/apparmor.d/
sudo install -m 0644 contrib/apparmor/usr.bin.i2pd-tui /etc/apparmor.d/
sudo apparmor_parser -r -W /etc/apparmor.d/usr.bin.i2pd
sudo apparmor_parser -r -W /etc/apparmor.d/usr.bin.i2pd-tui
```

Do not copy the container sample onto a normal host: it targets the
image paths `/usr/local/bin/i2pd`, `/entrypoint.sh` and
`/home/i2pd/data` and is selected per container with the Docker
AppArmor option. The sample includes `ssl_certs`, narrow ancestor reads
(`/`, `/home/`, `/home/i2pd/`, `/usr/`, `/usr/local/`, `/usr/local/bin/`
and `/i2pd_certificates/`) and the `/home/i2pd/data/ rw` directory rule in
addition to the recursive data rule and the retained deny rules.

Local changes belong in the local include files, not in the packaged
profiles, so package upgrades cannot overwrite them. Keep every added
rule as narrow as possible. For example, a custom data or torrent
directory needs its own directory and file rules in
`/etc/apparmor.d/local/usr.bin.i2pd`, and a custom TUI socket path
needs a matching rule in `/etc/apparmor.d/local/usr.bin.i2pd-tui`.
Remember to update the service definition too when the systemd unit's
`ReadWritePaths` or command-line paths change. AppArmor rules do not
replace the service manager's filesystem restrictions or DAC.

The IRC tunnel tutorial shows a local rule for a UNIX socket in
`/etc/i2pd/unrealircd`; any other custom tunnel, reseed, torrent or
log path follows the same pattern. Use `apparmor_parser -r` after
editing a local include, or reload the AppArmor service.

## Role separation and limitations

AppArmor attaches profiles to executable paths (or explicit hats and
profile transitions). The router's optional privilege-separation
workers are created by re-executing `/usr/bin/i2pd`, so they cannot be
assigned separate AppArmor profiles without daemon-side profile
transition support, which is not implemented. The `mixr` rule makes
each re-exec stay in the single `i2pd` profile. Consequently:

- AppArmor does not provide per-worker filesystem or network
  separation for the log, storage, reseed-verifier or other worker
  roles; their isolation comes from the separate POSIX capability,
  seccomp, Landlock, OpenBSD pledge/unveil and supervisor mechanisms.
- The router profile necessarily allows the core's network access and
  persistent state writes; the fork does not claim global privilege
  separation.
- The TUI has a separate process profile and no network or state-write
  access, but AppArmor is a pathname policy: local administrators can
  widen it through the local include. The profile is not a substitute
  for keeping `/var/lib/i2pd` mode `0700` and the TUI socket mode `0600`
  with its peer-credential checks.

## Validation status

The profiles are maintained statically. Debian packaging uses
`apparmor_parser -Q -T` for a parser-only check when the tool is
available, and the packaging smoke test checks the profile headers,
anchored `mixr` rule, ancestor/TUI rules, local includes and the TUI
confinement invariants without requiring a running AppArmor service.
The `apparmor-validation.sh`/`check-packaging.cmake`/inventory contracts
reject complain/unconfined/permissive/dontaudit rules and unbalanced
braces without requiring an enforcing kernel. A parser acceptance check proves syntax and
abstraction resolution on that host; it does not prove enforcing-mode
behavior, absence of AVC denials during tunnel and torrent activity, or
compatibility with every AppArmor 4.x/5.x kernel feature set.
Enforcing validation on a booted Debian, Ubuntu and Devuan host
(including a custom-path and TUI session) remains pending manual CI or
administrator verification. Do not describe these profiles as
dynamically validated or as complete privilege separation.
