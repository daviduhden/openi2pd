<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# FreeBSD portability status

FreeBSD is **not supported** as a release platform. The development
tree has an opt-in CMake path. There is no published openi2pd port or
`pkg` package. Source review only. Build and runtime tests are pending.

## Build and configuration

Use the [experimental build](../development/README.md#experimental-unix-ports)
with `I2PD_EXPERIMENTAL_UNIX=ON`, `I2PD_SERVICE_MANAGER=none` and Ninja.
Check the selected Clang, libc++, Boost, crypto library and ncursesw
headers and libraries together. FreeBSD base and packages can expose
different versions in separate prefixes. Keep the existing Linux and
OpenBSD packaging files out of the test installation. Use an absolute
executable path when starting workers.

The router can request two kinds of delegated storage. The following
example enables both for a dedicated non-root account. It assumes that
the account owns its data directory and has no supplemental groups beyond
its primary group. The directory must deny writes by group and others.

```ini
[privsep]
enabled = true
log = false
routerstorage = true
artifacts = true
```

`routerstorage` controls the fixed router files. `artifacts` needs
`enabled` and covers typed records such as peer profiles, router caches
and address book state. Explicitly turn off `log` for this configuration.
The log supervisor, isolated torrent storage, network, signing and
reseed verification workers have no FreeBSD profile. Requests for
unavailable isolation or failed mandatory setup stop the affected
startup path. To undo the example, stop the router and restore the
previous configuration and data permissions as a unit.

## Experimental rc.d template

The source tree contains a disabled FreeBSD rc.d script and a shared
service helper. CMake installs neither file. For a test host, reserve
a dedicated non-login `i2pd` account with primary group `i2pd`. Keep both IDs
nonzero and use this identity for one router only. Stop any previous
service before staging the files. Do not mix this layout with another
`i2pd` package or reuse a personal data directory.

| File or directory | Owner and mode |
|---|---|
| `/usr/local/etc/rc.d/i2pd` from `contrib/freebsd/i2pd.rc` | `root:wheel` 0755 |
| `/usr/local/libexec/i2pd-service` from `contrib/rc.d/i2pd-service` | `root:wheel` 0644 |
| `/usr/local/bin/i2pd`, `/usr/local/share/i2pd/certificates/` | `root:wheel` 0755 |
| `/usr/local/etc/i2pd/` and its `tunnels.conf.d/` directory | `root:i2pd` 0750 |
| `i2pd.conf`, `tunnels.conf` and tunnel fragments under that tree | `root:i2pd` 0640 |
| `/var/db/i2pd/` | `i2pd:i2pd` 0700 |

Provision real directories and regular files. Keep the helper, all
parent paths, configuration, libraries and certificates under
administrator control. Review ACLs and certificate contents separately.
The helper checks the state directory, executable and certificate
directory at startup. It does not repair permissions, inspect every
ancestor or create the service account.

The [rc.d framework](https://docs.freebsd.org/en/articles/rc-scripting/)
reads `i2pd_enable` from `/etc/rc.conf`. It defaults to `NO`. For an
isolated trial, use [service(8)](https://man.freebsd.org/cgi/man.cgi?query=service&sektion=8)
with `service i2pd onestart`, `service i2pd onestatus` and
`service i2pd onestop`. Stop the trial explicitly before shutdown.
Setting `i2pd_enable="YES"` selects boot startup. Use the regular
`start`, `status`, `reload`, `restart` and `stop` actions in that case.

## Shared configuration checks

The FreeBSD, NetBSD and macOS templates require both configuration
directories and two readable files, `i2pd.conf` and `tunnels.conf`.
The helper checks their owners and modes and applies the same file
checks to every name ending in `.conf` under `tunnels.conf.d/`, including
hidden files. Each configuration file must be regular with one hard
link. Symlinks fail the check. Keep these paths stable while the helper
and daemon read them.

Allow at most 255 fragments in addition to `tunnels.conf`. Their combined
size, including `tunnels.conf`, can be at most 4 MiB. The daemon also
charges imported filter data against that budget. `i2pd.conf` is separate.
The helper checks metadata only. Check the contents before requesting a
restart because a parsing error can leave the service stopped.

## BSD process control

FreeBSD and [NetBSD](NETBSD.md) run every action as `i2pd` through
[chroot(8)](https://man.freebsd.org/cgi/man.cgi?query=chroot&sektion=8)
with the existing root `/` and only the service group. This changes
credentials and provides no filesystem confinement. The helper uses
umask 0077 and backgrounds `i2pd --foreground --service` in
`/var/db/i2pd`. The daemon owns `i2pd.pid`, `i2pd.log` and the optional
`i2pd-tui.sock` there. Use the same identity and an explicit
`--socket=/var/db/i2pd/i2pd-tui.sock` for the terminal client.

The helper checks the child after one second. A match confirms only
that a process exists. Check the private log and local status separately.
There is no automatic restart. Process lookup uses
[pgrep(1)](https://man.freebsd.org/cgi/man.cgi?query=pgrep&sektion=1)
with the full argument list, both user IDs and real group. Missing,
ambiguous or changing matches prevent signaling. A process can change
its arguments, and PID reuse remains possible between lookup and signal.
Investigate a failed lookup before retrying. Never signal a PID copied
from the state directory.

The BSD helper repeats the configuration checks before `reload` and
`restart`. A broken configuration still permits `status` and `stop`.
`reload` sends SIGHUP for the tunnels. Signal delivery cannot confirm
that new settings took effect. `stop` sends one SIGINT to the router
and allows up to 660 one-second waits for the [shutdown sequence](../service-management.md).
Check the host's overall shutdown deadline separately. A timeout fails
the action without sending SIGKILL or starting a replacement.
Check the current state before retrying because another SIGINT can
end a transit drain early.
`restart` requires a running router and checks file metadata before
stopping it. Stop with the original helper before changing its arguments.
Back up the complete private directory and configuration after exit.
Preserve the keys, `i2pd.lock`, tags and destinations on upgrade or removal.

## Process boundary

The parent keeps ownership of each child. It assigns a local
`SOCK_SEQPACKET` channel at descriptor 3 and a preopened directory at
descriptor 4. A one-use identity record travels on descriptor 5. The
child drops privileges and uses [procctl(2)](https://man.freebsd.org/cgi/man.cgi?query=procctl&sektion=2)
to disable privilege gain from set-ID images and deny tracing. After
startup the child enters [Capsicum](https://man.freebsd.org/cgi/man.cgi?query=cap_enter&sektion=2)
with reduced [descriptor rights](https://man.freebsd.org/cgi/man.cgi?query=rights&sektion=4).
Failure to enter capability mode or confirm the required rights stops
the worker.

Each worker channel requires [persistent sender credentials](https://man.freebsd.org/cgi/man.cgi?query=unix&sektion=4).
The receiver checks `SCM_CREDS2` on records and rejects transferred
descriptors. The [TUI](../tui-ipc.md) uses a separate pathname connection.
These restrictions apply to the workers. The parent still has filesystem
and transport access. Neither the OpenBSD `pledge` profile nor jail
confinement follows from enabling this code.

## Evidence needed for distribution

Distribution is **Blocked** pending native amd64 and arm64 builds,
tests and an upgrade plan. In addition to the portable suite, check
`test-freebsd-capsicum` with an unprivileged service identity, capability
mode available and no active tracer. Record skipped cases separately.
Check operation in jails, kernel refusal, descriptor limits, restarts,
access after shutdown and the two directions of a 32 KiB transfer.
The negative syscall cases require a kernel policy that returns errors
instead of terminating the caller on capability violations.

Exercise the disabled boot path, a one-time start, configuration
refusal, an occupied directory, signal delivery with both workers,
timeout and upgrade with a reused identity. Include hidden fragments,
broken links, unexpected owners and inputs at and over both limits.
Check that the service user can read the complete argument list. See
[init systems](INIT-SYSTEMS.md) and the [compatibility matrix](COMPATIBILITY.md).
