<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Architecture review map

Start at the [runtime overview](../../docs/architecture.md). Trace the
data owner, executor, cancellation authority and durable state together.

| Change | Cross-check |
|---|---|
| Transport or netDb | libi2pd, RouterContext, I2NP consumers, signed records and exact Java peer |
| Client service | libi2pd_client, Streaming registrations, destination shutdown, reload and timer callbacks |
| IPC | privsep/Protocol.h, role registry, OS adapter, supervisor, both endpoints and negative tests |
| Torrent | service-thread ownership, disk plan, storage backend, Android grants, TUI verbs and JNI allowlist |
| Admin | daemon/TuiServerCommon.cpp, TuiProtocol.h, platform front ends, catalogs and redaction |
| Build | build/CMakeLists.txt, test registration, installed exports and packaging consumers |
| Optional applications and portability | `applications/PlatformCapabilities.*`, `PrivateStorage.*`, `LocalSocket.*`, `RouteGuard.*`, `mail/`, `irc/`, `docs/platforms/compatibility.md`; shared adapters, private ACL/path rules, capability statuses, ReactOS/FreeDOS fail-closed boundaries |
| Security control or sandbox | [security register](../security/README.md), trust/process matrices, IPC/descriptor policy, platform policy, human security guides, pending validation and prepared negative tests |

A process diagram describes authority only where the OS policy and
resource handoff enforce it. The core retains network and write access.
