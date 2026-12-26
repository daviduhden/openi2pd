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

Read [the design records](../../docs/architecture/README.md). Permanent
constraints include no desktop JVM, browser administration or clearnet
BitTorrent path. Version pins, CI runners and package availability are
observations that require rechecking. The earlier web console, on-demand
OpenBSD post-pledge worker launch and Python tooling are historical.
