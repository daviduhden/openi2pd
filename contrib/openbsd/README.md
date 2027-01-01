<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: README.

Documents project documentation.

-->

# OpenBSD configuration

Use `i2pd.conf` as the packaged configuration in `/etc/i2pd`, with
`--service --conf=/etc/i2pd/i2pd.conf`. Tunnel configuration lives below
`/etc/i2pd` (root-managed); service data, including the router keys and
`i2pd.pid`, lives in `/var/i2pd`. The rc.d script also selects
`/usr/local/share/i2pd/certificates` as `certsdir`; the sample configuration in this tree
uses the same path so foreground and service starts agree (keep the packaged
configuration in sync with the rc.d flags). The example logs to syslog. The
former HTTP console no longer exists; use the local `i2pd-tui` administrative
client over the same-UID UNIX socket when an interactive view or the closed
typed administrative command set is needed.

The local TUI socket defaults to `/var/i2pd/i2pd-tui.sock` (mode 0600). A
custom `tui.socket` path is unveiled with `rwc` permissions; no additional
pledge promise is required. If the socket cannot be created, the router logs a
warning and continues headless.

## Sandbox

The sandbox uses the effective configuration paths after daemonization.
Paths set by the command line (as the rc.d script does) win over the file, so
`certsdir`, `tunconf` and `tunnelsdir` in `i2pd.conf` are only fallbacks for
manual starts. `SIGHUP` can reload tunnel definitions, but it cannot add a
filesystem path that was not unveiled at startup; restart after changing a
configured path.

The default runtime policy is:

```text
stdio rpath wpath cpath fattr inet dns unix flock recvfd
```

plus `mcast` when UPnP is enabled. `recvfd` is the bounded worker-channel
receive promise; there is no `exec`, `id`, `chown`, `route`, `settime` or
arbitrary descriptor-passing API. When `privsep.log` or `privsep.reseedverifier`
is active, the runtime core retains `proc` only for bounded child
reaping/signalling. No pledge phase contains `exec` or `error`: every worker is
created before the first pledge, which adds only `unveil` when enabled (plus
the configured `recvfd`, `proc` and `mcast` window tokens) so startup can read
`openbsd.unveil_file` and apply the documented rules. The final runtime pledge
then drops `unveil` and any promise not selected for runtime.

Additional notes:

- `unix` permits the TUI and I2PControl local sockets, including
  bind/listen/accept and peer credentials; `stdio` covers poll and
  receive/send, `cpath` covers removing the socket, and `fattr` covers the
  0600 `chmod`.
- With `log = syslog` and a core-owned sink, `/dev/log` is unveiled with `w` (a delegated log worker owns the sink instead). The `unix` promise
  alone does not authorize the filesystem lookup performed by `connect(2)`.
  Name-service files (`/etc/resolv.conf`, `/etc/hosts`, `/etc/services`,
  `/etc/protocols`) are opened internally by libc under the `dns` promise and
  do not need separate unveil rules.
- `reseed.file` may be an `https://` URL. URLs are left unchanged during
  canonicalization and are not treated as filesystem paths during unveil
  setup; a local path is unveiled read-only. Dynamic reseed remains a
  validation item, not a claimed result.
- `i2pcontrol` TLS certificate/key leaves are provisioned input. Existing,
  partial or delegated leaves are unveiled read-only (`r`) and never replaced;
  only a direct-storage pair with both leaves absent is unveiled `rwc` for
  create-only startup provisioning. Provisioned leaves must be private
  single-link regular files owned by the service user (`0600` or `0400`);
  linked, foreign, lax, malformed, mismatched, encrypted or partial inputs
  fail startup closed. An I2PControl UNIX socket, when configured, is
  unveiled with `rwc`. A SOCKS outproxy without a port (a local socket) is
  unveiled with `w`.
- `openbsd.unveil_file` lists extra paths, one per line; each is unveiled with
  `rwc`. Use absolute paths. `openbsd.pledge_file` is a fail-closed **true
  subset selector**, not an additive list: when present, the selected tokens
  are the final runtime promise set in canonical base order. Every token must
  already belong to the runtime base set, comments, blank lines, empty
  selections and unknown tokens abort startup, and runtime forbidden tokens
  (`exec`, `error`, `id`, `chown`, ...) are rejected. `proc` is selectable only
  when the configured base already includes it for child reaping
  (`privsep.log` or `privsep.reseedverifier`) and must be selected in that
  case. The selection must retain the required floor: `stdio rpath wpath cpath
  fattr`, plus `recvfd`, `proc` when reaping is configured and `mcast` when
  UPnP is enabled; omitting one fails startup with a bounded diagnostic. The
  startup first pledge remains the full fixed superset (with `unveil` when
  enabled), and the runtime set must be a subset of it.
- `privsep.log` requires `log = file` or `log = syslog`: a foreground/stdout
  sink is rejected at startup because worker standard descriptors are pinned
  to `/dev/null` and would silently discard records. The supervisor/log pair
  is spawned while the core is unpledged, and each process installs its own
  policy after `execve`. Workers refuse to run as root; run the service as
  `_i2pd`. The supervisor owns log-worker replacement, including a bounded
  backoff delay and readiness/stability reset when the pre-created reserve is
  promoted. If the supervisor itself dies, the core does not fork a
  replacement under the runtime sandbox (and the process-creation barrier is
  installed only when the OpenBSD sandbox is active); logging stops without a
  local fallback.
- Storage, network, crypto and admin policy profiles exist in
  `privsep/OpenBSDSandbox`, but those worker backends are not yet migrated into
  the core. Do not describe `privsep.enabled` as full privilege separation.

The pidfile defaults to `/var/i2pd/i2pd.pid`. It is opened with
`O_CLOEXEC | O_NOFOLLOW`, must be a regular file, is locked with `lockf(3)`
and is restricted to 0600. A symlink, directory or otherwise replaced path is
rejected. The PID lock is held while router data is saved during shutdown, and
the file is removed only if the path still refers to the locked inode. Keep the
pidfile in a directory that is not writable by other users: `O_NOFOLLOW` and
the inode check reduce, but cannot eliminate, path races in a shared directory.

The former port patch for the UDP cleanup timer is unnecessary on current
upstream: that timer has been removed from ClientContext.

## rc.d service

`i2pd.rc` is the canonical OpenBSD rc.d template for the `net/i2pd` port.
`port/` contains a merge template (`Makefile`, `PLIST` and `pkg/README`) for
the external ports tree; it is not installed or built by CMake.
Install it as `/etc/rc.d/i2pd` (or let the port's PLIST `@rcscript` do so).
The ports framework may substitute `TRUEPREFIX`, `LOCALSTATEDIR` and
`SYSCONFDIR`, so compare the rendered file rather than the template. Install
`i2pd.login` as `/etc/login.conf.d/i2pd`. The class is selected by the
account's class field, not by the drop-in file: the PLIST `@newuser` line binds
`_i2pd` to class `i2pd`, and `useradd -class i2pd` does the same for a manual
setup. The drop-in only supplies the class definition, so both are required:

```sh
install -m 0644 i2pd.login /etc/login.conf.d/i2pd
# only needed when /etc/login.conf.db exists
cap_mkdb /etc/login.conf
rcctl enable i2pd
rcctl start i2pd
```

The port must create `_i2pd` with login class `i2pd` and install
`login.conf.d/i2pd`; the PLIST `@newuser` line binds the class explicitly.
If the class is missing, `rc.subr` falls back to the `daemon` class and the
8192-descriptor/umask policy is not applied. Verify it with
`getcap -f /etc/login.conf.d/i2pd i2pd`; `id -c` reports the class of the
calling shell, not of the service account. A minimal manual account setup is:

```sh
useradd -class i2pd -s /sbin/nologin -d /var/i2pd _i2pd
```

The script runs `i2pd --foreground --service` as `_i2pd` with an explicit
pidfile, `/var/i2pd` as the data directory, `/etc/i2pd` for configuration and
`/usr/local/share/i2pd/certificates` for certificates; `rc_bg=YES` lets rc.subr background
the foreground process. A successful `rcctl start` means rc.subr started the
process, not that the router finished initializing; use `rcctl check i2pd` and
inspect the log or pidfile for startup errors. The template sets
`rc_stop_signal=INT` and `daemon_timeout=660`, so `rcctl stop` requests the
daemon's ordered shutdown plus the transit-tunnel drain and waits up to 660
seconds before rc.subr escalates. With no transit tunnels the router exits
promptly. `rcctl reload` sends `SIGHUP` (tunnel configuration reload).

The TUI is a client, not a service. The default socket is mode 0600 inside a
0700 `/var/i2pd`, and the server accepts only a same-UID peer (checked by
`getpeereid` on OpenBSD), so a same-UID client may read status and issue the
closed set of typed administrative/torrent commands. Run the client as the
service account (or configure a socket path with matching ownership):

```sh
doas -u _i2pd i2pd-tui --datadir=/var/i2pd
```

Log rotation should send `SIGUSR1` after moving the file. Adjust the
port/package variables (`TRUEPREFIX`, `LOCALSTATEDIR`, `SYSCONFDIR`) only
through the ports framework, not by editing the installed copy.

See the [OpenBSD dynamic validation
checklist](../../docs/security/openbsd-validation.md) for the checks that have
not been executed in this tree.
