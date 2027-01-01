<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# macOS portability status

macOS (Darwin) is **not supported** as a release platform. There are no
OpenI2Pd macOS binaries or bottles.
Source review only. Build and runtime tests are pending.

## Development build

Use the [experimental build](../development/README.md#experimental-unix-ports)
with `I2PD_EXPERIMENTAL_UNIX=ON` and `I2PD_SERVICE_MANAGER=none`.
Select C++23-capable Apple Clang and libc++, the target macOS SDK and
matching dependency architectures. Use dynamic system libraries.
CMake rejects `WITH_STATIC` for Darwin. Check
the selected prefix for the compiled Boost libraries, the crypto provider,
zlib, MiniUPnPc when enabled and wide-character curses.

Check both arm64 and x86_64 independently. Use a private data directory.
Exercise mixed-case cache names on case-sensitive and case-insensitive
volumes. Test terminal resize, suspension, startup, locking and shutdown
from an ordinary user account.

## Security and service limits

Local TUI administration uses a Unix stream socket with a peer identity
check. Apple's [local protocol table](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/kern/uipc_proto.c)
lists stream and datagram endpoints. The presence of `SOCK_SEQPACKET` in
a header does not establish a local record transport. The router rejects
requested isolated worker profiles. The development build provides no
XPC service, App Sandbox entitlement or Keychain storage for router keys.

## Experimental launchd template

The development tree includes a [system LaunchDaemon](https://developer.apple.com/library/archive/documentation/MacOSX/Conceptual/BPSystemStartup/Chapters/CreatingLaunchdJobs.html)
template in `contrib/macos/dev.uhden.i2pd.plist`. CMake installs
neither this file nor its helper. For an isolated trial, reserve
a dedicated non-login `i2pd` account with a private primary group
`i2pd`. Both IDs must be nonzero. Review the account's supplementary
groups, ACLs and access to other files. Do not share it with another
service or a personal router.

| File or directory | Owner and mode |
|---|---|
| `/Library/LaunchDaemons/dev.uhden.i2pd.plist` | `root:wheel` 0644 |
| `/opt/i2pd/libexec/i2pd-service` from `contrib/rc.d/i2pd-service` | `root:wheel` 0644 |
| `/opt/i2pd/bin/i2pd`, `/opt/i2pd/share/i2pd/certificates/` | `root:wheel` 0755 |
| `/opt/i2pd/etc/i2pd/` and its `tunnels.conf.d/` directory | `root:i2pd` 0750 |
| `i2pd.conf`, `tunnels.conf` and tunnel fragments under that tree | `root:i2pd` 0640 |
| `/private/var/db/i2pd/` | `i2pd:i2pd` 0700 |

Use real directories and regular files. Keep the helper, all parent
paths, libraries, certificates and configuration under administrator
control. The private log writer refuses symlinks in its path. Keep
`/private/var/db/i2pd` spelled out. Run the terminal client as the
service user with `--socket=/private/var/db/i2pd/i2pd-tui.sock`.

The [property list](https://github.com/apple-oss-distributions/launchd/blob/main/man/launchd.plist.5)
sets the account, group, working directory and decimal `Umask` 63
(octal 0077). The helper checks the service identity and file modes,
then replaces itself with `i2pd --foreground --service`. The router
owns `i2pd.pid`, `i2pd.log` and the optional socket in its private
directory. It reads role requests from `i2pd.conf`.

The [shared configuration checks](FREEBSD.md#shared-configuration-checks)
cover both required files and every `.conf` fragment at startup.
Include hidden names when counting the 255 allowed fragments. They
share a 4 MiB budget with `tunnels.conf` and imported filter data.
Review ownership and permissions before sending SIGHUP because a
direct signal bypasses the helper.

The template sets `Disabled` and leaves `RunAtLoad` and `KeepAlive`
false. Check the effective disabled state in launchd because a previous
override can persist. Use the system domain and service label
`dev.uhden.i2pd` for explicit registration and a manual start.
Inspect the job's exit status and the local router separately.
There is no automatic restart or readiness notification.

At system shutdown launchd sends SIGTERM, which requests prompt ordered
shutdown. The template requests an `ExitTimeOut` of 660 seconds before
forced termination. For a planned transit drain, send SIGINT once
through launchd and wait for exit before unloading the job. SIGHUP
requests a tunnel reload only. Preserve the private state, keys,
`i2pd.lock` and configuration when replacing or removing the template.

Packaging remains **Blocked** pending native build, signing and service
evidence. Check both architectures with the host's `launchd.plist(5)`
and `launchctl(1)`. Verify disabled startup, account and path refusals,
fragment limits, the foreground process, private logs, shutdown timing,
upgrade and uninstall. Exercise worker refusal and terminal access on
each host.

The [Homebrew formula](HOMEBREW.md) retains `depends_on :linux`. On macOS,
`brew install i2pd` selects the separate PurpleI2P project. See the
[compatibility matrix](COMPATIBILITY.md), [init systems](INIT-SYSTEMS.md)
and [installation guide](../user-guide/install.md).
