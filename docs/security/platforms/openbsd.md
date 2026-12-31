<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: OpenBSD security.

Documents OpenBSD platform isolation.

-->

# OpenBSD security and isolation

OpenBSD is a supported platform and keeps LibreSSL, Clang/libc++ and
`rc.d` compatibility. The daemon creates allowed workers before its first
`pledge(2)`/`unveil(2)` installation and never requests `exec` or `error`
promises. The core drops to a runtime pledge that keeps only required
`stdio rpath wpath cpath fattr inet dns unix flock recvfd` and optional
`proc`/`mcast` promises; worker profiles grant only their role
(`stdio`, `stdio unix`, storage `stdio rpath wpath cpath`, etc.). Workers
inherit fixed descriptors, use anonymous `socketpair` channels with
`getpeereid(3)` and a one-shot identity record, and reject euid 0.

## Worker transport and policy

The `privsep/OpenBSDImsg` adapter carries the same versioned, bounded frame
contract over `imsg`, including explicit enforcement modes, descriptor
policy checks, absolute deadlines and a shared eight-failure violation
budget. `AdoptValidated()` applies the `Endpoint` policy, and the
malformed-payload refusal path validates the outer imsg envelope before
answering. Production worker channels remain `SOCK_SEQPACKET` because
`MAX_IMSGSIZE` (16 KiB) cannot carry legitimate router-storage replies up
to 32 KiB without protocol fragmentation; supervisor/worker lifecycle,
reserve promotion and preparation-time limits remain separate from the
transport.

Crypto and Admin policy roles use `stdio` only because their channel is
already connected; OpenBSD `stdio` permits `sendmsg(2)`/`recvmsg(2)` on an
already-open socket without an address or descriptor passing, so only
roles that create or address sockets retain `unix`. The log supervisor
uses `stdio proc` and promotes one pre-created reserve; a dead supervisor
is not respawned by the pledged core. Isolated torrent storage uses
pre-created reservations because post-pledge `exec` is unavailable.

Memory hygiene uses `explicit_bzero`, `freezero`, `recallocarray` and
`arc4random_buf` where available. Unsupported storage/network/crypto
delegation claims remain fail-closed and retain the core legacy authority
during migration. `proc` still permits `fork` at the kernel boundary; the
application blocks later launches through its own process-creation gate,
not through pledge. A dead log supervisor or exhausted reserve cannot be
replaced under the runtime policy and requires a service restart.

Host validation of pledge/unveil families, `imsg`, descriptor authority,
Capsicum-independent path checks and restart behavior is pending manual
OpenBSD CI; see [OpenBSD validation](../openbsd-validation.md) and
[process capabilities](../process-capabilities.md).
