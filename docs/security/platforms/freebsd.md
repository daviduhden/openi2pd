<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: FreeBSD security.

Documents FreeBSD platform isolation.

-->

# FreeBSD security and isolation

FreeBSD remains an experimental opt-in port (`I2PD_EXPERIMENTAL_UNIX`) with
an in-tree `rc.d` template and no stable release package or binary claim.
Fixed router files and data artifacts can be delegated to separate storage
workers which inherit a directory descriptor and enter Capsicum with
`cap_enter(2)`, `cap_rights_limit(2)`, `cap_ioctls_limit(2)` and
`cap_fcntls_limit(2)` where available.

Descriptor rights are narrowed before configuration handling; an attempted
rights expansion is refused without mutating the descriptor. Channels are
checked as non-listening `SOCK_SEQPACKET` AF_UNIX sockets with persistent
peer credentials. Storage workers validate non-root real/effective/saved
UID/GID and primary-group-only supplementary state, deny socket creation
and rely on the worker implementation for allowed leaf names. The core
retains its legacy network and write authority, and no independent UID or
per-key boundary is implied.

NetBSD uses its own native portability path rather than assuming OpenBSD
or FreeBSD APIs are interchangeable. Jails, Capsicum runtime enforcement,
real peer credentials, service installation, sanitizer runs and package
installation remain pending manual host validation; source inspection is
not runtime evidence. See [process capabilities](../process-capabilities.md),
[secure storage](../secure-storage.md) and the
[platform compatibility guide](../../packaging/COMPATIBILITY.md).
