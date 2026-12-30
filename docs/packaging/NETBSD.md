<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# NetBSD portability status

NetBSD is **not supported** as a release platform. The development tree
has no openi2pd pkgsrc package. Distribution remains **Blocked**.
Source review only. Build and runtime tests are pending.

## Development build

Use the [experimental build](../development/README.md#experimental-unix-ports)
with Ninja, `I2PD_EXPERIMENTAL_UNIX=ON` and `I2PD_SERVICE_MANAGER=none`.
Check the compiler, C++23 library, Boost, crypto provider and ncursesw
from the selected prefix together. CMake checks the local credential
interfaces against the target headers and libraries.

The [local terminal](../tui-ipc.md) uses a connected pathname stream.
The [NetBSD socket interface](https://man.netbsd.org/unix.4) exposes the
peer's effective identity through `LOCAL_PEEREID` at `SOL_LOCAL`.
The development build has no isolated worker profile. An isolation
request must fail. The rc.d template leaves those settings in the
router configuration. The core retains access to keys, files and the
network.

## Experimental rc.d template

The [NetBSD rc.d system](https://www.netbsd.org/docs/guide/en/chap-rc.html)
uses `/etc/rc.d` for active scripts. CMake does not install or activate
the template. For an isolated trial, use a dedicated non-login
`i2pd` account with primary group `i2pd`, nonzero IDs and no additional
groups. Reserve the identity for one router and check for conflicting
packages and rc.d scripts before staging the files.

| File or directory | Owner and mode |
|---|---|
| `/etc/rc.d/i2pd` from `contrib/netbsd/i2pd.rc` | `root:wheel` 0755 |
| `/usr/pkg/libexec/i2pd-service` from `contrib/rc.d/i2pd-service` | `root:wheel` 0644 |
| `/usr/pkg/bin/i2pd`, `/usr/pkg/share/i2pd/certificates/` | `root:wheel` 0755 |
| `/usr/pkg/etc/i2pd/` and its `tunnels.conf.d/` directory | `root:i2pd` 0750 |
| `i2pd.conf`, `tunnels.conf` and tunnel fragments under that tree | `root:i2pd` 0640 |
| `/var/db/i2pd/` | `i2pd:i2pd` 0700 |

Use real directories, regular files and administrator-controlled
ancestors. Review ACLs, certificates, libraries and every fragment.
The [shared configuration checks](FREEBSD.md#shared-configuration-checks)
cover both required files and all `.conf` fragments, including hidden
names, at start, restart and reload. Allow 255 fragments plus
`tunnels.conf` at most. They share a 4 MiB budget with imported filter
data. The helper never changes ownership or creates the account.
The router writes its PID, private log and optional local socket under
`/var/db/i2pd`.

Leave `i2pd=NO` in `/etc/rc.conf` for manual trials. The default is
disabled. Use `/etc/rc.d/i2pd onestart`, `/etc/rc.d/i2pd onestatus`
and `/etc/rc.d/i2pd onestop`. Stop the trial explicitly before shutdown.
Setting `i2pd=YES` selects boot startup and the regular `start`,
`status`, `reload`, `stop` and `restart` actions.

Each action drops privileges through [chroot(8)](https://man.netbsd.org/chroot.8)
with the root unchanged. The shared [BSD process control](FREEBSD.md#bsd-process-control)
helper backgrounds `i2pd --foreground --service`. It requires one
[matching command](https://man.netbsd.org/pgrep.1) before signaling.
SIGHUP requests a tunnel reload. SIGINT allows a transit drain.
After 660 one-second waits, a stop fails and a restart cannot proceed.
Confirm the host's own shutdown deadline and the process state before
replacing files. Preserve the private state and configuration on removal.

## Native checks

Check amd64 and arm64 separately. Exercise `test-unix-peer` and
`test-unix-port-policy`, missing accounts, protected and redirected
paths, failed lookups, restart, simultaneous starts, shutdown and an
upgrade that retains the router identity. Check that invalid fragments
prevent reload and restart while status and stop remain available.
Check the TUI as the service user with
`--socket=/var/db/i2pd/i2pd-tui.sock` and verify rejection
of a different user. See [init systems](INIT-SYSTEMS.md) and the
[compatibility matrix](COMPATIBILITY.md).
