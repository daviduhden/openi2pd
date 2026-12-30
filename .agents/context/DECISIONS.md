<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Decision register

| Decision | Scope | Revisit when |
|---|---|---|
| ADR-001 and ADR-005 | Supervised workers, bounded capability delegation, legacy core still privileged | An enforced role split and negative evidence exist |
| ADR-002 | Typed IPC with per-operation version floors | A new operation needs a negotiated contract |
| ADR-003 | Java 25 Android, Material 3 Views, stable installation identity | Android runtime and toolchain evidence changes |
| ADR-004 | C++23, CMake/Ninja, POSIX make wrapper and Perl helpers | Toolchain floors change |
| ADR-006 | Preserve technical identifiers and project branding | An explicit migration is designed |
| CRY-4501 | Retain a verified static pair and allocate agreement state per call. A lost persistence receipt can only be retried for its fixed record. | Provider lifetime, transport rotation or key storage changes |
| CONC-4510 | The service thread owns SCM status and shutdown. Handlers submit bounded control intent. The desktop also observes host health. | Native service or UI hosts change |
| MAIL-4502 | Private Unix draft snapshots are opt-in. The file authorizes no operations, and a restored copy always requires delivery review. | An authenticated local store and explicit migration are designed |
| PORT-4502, PORT-4503 | Gate source builds separately from release support. Only FreeBSD storage uses a capability worker among the three experimental ports. Services stay outside installation. | Native build, role, sandbox, upgrade and service evidence is available per platform |
| MEM-4501, STORE-4501 | A shared RouterInfo snapshot has a producer-supplied extent. Consumers never lengthen it, including on rejected input. | A producer needs a different, explicitly typed transfer contract |
| PGP-4501 | A desktop GPGME helper owns the provider and accepts semantic requests through one private channel. The parent reviews exact public bindings and passes prepared bytes to SMTP. | A supported provider changes its import, engine, trust or process contract |
| PORT-4504 | Optional Windows mail/IRC reuse shared terminal, route-guard, local-socket, private-storage, console and credential adapters without linking router archives. Capability probes fail closed; Windows OTR requires a dynamic same-UCRT provider and Windows OpenPGP remains in-process pending a reviewed helper. ReactOS is experimental/fail-closed; FreeDOS is blocked/remote-backend-required. | A Windows helper worker role, provider isolation model or experimental toolchain is validated |

Read [the design records](../../docs/architecture/README.md). Permanent
constraints include no desktop JVM, browser administration or clearnet
BitTorrent path. Version pins, CI runners and package availability are
observations that require rechecking. The earlier web console, on-demand
OpenBSD post-pledge worker launch and Python tooling are historical.
