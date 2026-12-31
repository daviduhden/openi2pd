<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent platform capability notes.
-->

# Platform capabilities and fail-closed rules

Canonical references:
[`docs/architecture/platform-capabilities.md`](../../docs/architecture/platform-capabilities.md)
and [`docs/security/process-capabilities.md`](../../docs/security/process-capabilities.md).

| Platform | Native controls used | Current limits |
|---|---|---|
| OpenBSD | pledge/unveil, socketpair, getpeereid, explicit_bzero/freezero, hardened optional imsg adapter | Production transport remains `SOCK_SEQPACKET`; `stdio` covers addressless `sendmsg`/`recvmsg` on the inherited channel, so only Network grants `unix` and none grants `sendfd` (imsg fd passing documented separately); `AdoptValidated` applies `Endpoint`, validates outer envelope on malformed payloads, checks deadlines/budgets/public `I2PD_HAVE_IMSGBUF_GET`; O_PATH/FD_CLOEXEC checks; core remains unpledged until worker provisioning; no native credential-store adapter is wired, so `CredentialProtection` reports `BLOCKED_BY_PLATFORM`; host validation pending |
| Linux | seccomp-BPF restriction bits + socket scope, Landlock, no-new-privs, capability drop, unprivileged user/group, optional network namespace, pidfd/close-range, cgroup-v2 helper | Core legacy profile; seccomp monotonic stacking, cgroup root/`//` rejection and single-write control validation are static; cgroup deadlines/enforcement and real kernel ABI evidence pending; no systemd/SELinux/AppArmor assumption in core; no wired credential-store adapter, so `CredentialProtection` reports `BLOCKED_BY_PLATFORM` |
| FreeBSD | Capsicum storage workers, descriptor rights, rc.d template | Experimental; saveset real/effective/saved identity, primary-group-only list, seqpacket/peer/rights checks and live Capsicum/jail validation pending; `CredentialProtection` reports `BLOCKED_BY_PLATFORM` without a wired native adapter |
| Windows | protected named pipes with canonical SID validation, explicitly applied and read-back low-integrity no-write-up mandatory label for low-integrity/container peers, read-before-impersonate peer PID/session/integrity/container/capability checks, restricted-token and AppContainer roles, Job Objects, mitigation attributes, NUL-pinned worker stdio with read-only and validated inherited non-console handle fallbacks, DPAPI/Credential Manager adapters | Restricted tokens retain only the enabled SeChangeNotifyPrivilege traversal privilege, delete all other privileges and validate effective privilege/admin-group state rather than `TokenElevation`; `AcceptBound` requires low integrity/container policy and has an explicit test-only same-process seam; protected directory DACLs, `CREATE_UNICODE_ENVIRONMENT` minimal system-only environment, MSYS2 DLL closure and static flags are pinned; cross-user/service/SACL/token runtime validation pending; DPAPI/Credential Manager adapters are statically reviewed but optional clients keep credentials episodic unless wired explicitly |
| macOS | experimental source/launchd boundary; conservative public capability reporting | No production worker sandbox/XPC/Keychain backend; credential protection and privilege separation report `BLOCKED_BY_PLATFORM`; no distribution packaging |
| Android | app sandbox, explicit manifest components/permissions, Java 25 Views, SAF/Binder/JNI boundaries, isolated service where compatible, validated About security status | Status checks validated backup/network XML sections, cleartext denial and signature/signatureOrSystem permission bases (privileged flag alone does not upgrade normal/dangerous), but reports manifest declarations rather than native seccomp/no-new-privs/isolated-service startup; app UID shared by UI/router/torrent processes; Android Keystore/credential protection has no wired app adapter and reports `BLOCKED_BY_PLATFORM`; device/API29/provider validation pending |
| ReactOS / FreeDOS | explicit experimental fail-closed gates | Not validated; no unrestricted fallback |

A capability declaration or resolveable export never proves enforcement.
Mandatory isolation failure refuses the affected operation/startup and
reports a bounded diagnostic without exposing paths or secrets. The
effective role set and legacy core authority are exposed read-only through
the TUI `STATE`/Status view (platform runtime-detected for ReactOS and
confirmed log delivery/configured role markers) and the Android security
status surface; neither claims sandbox installation or worker liveness
validation.

## Isolation status matrix

Statuses are source-tree assessments, never runtime validation. Update a
cell only with the corresponding source change and prepared regression.

| Component | OpenBSD | Linux | FreeBSD | Windows | macOS | Android |
|---|---|---|---|---|---|---|
| Supervisor | STATICALLY_REVIEWED | STATICALLY_REVIEWED | PARTIAL | STATICALLY_REVIEWED | MISSING | NOT_APPLICABLE |
| Transport | PARTIAL | PARTIAL | PARTIAL | MISSING | MISSING | MISSING |
| Storage | STATICALLY_REVIEWED | STATICALLY_REVIEWED | STATICALLY_REVIEWED | STATICALLY_REVIEWED | MISSING | PARTIAL |
| Identity/crypto | PARTIAL | PARTIAL | PARTIAL | PARTIAL | MISSING | PARTIAL |
| Configuration/admin | PARTIAL | PARTIAL | PARTIAL | PARTIAL | PARTIAL | PARTIAL |
| Logs | STATICALLY_REVIEWED | STATICALLY_REVIEWED | PARTIAL | STATICALLY_REVIEWED | MISSING | PARTIAL |
| I2PSnark | STATICALLY_REVIEWED | STATICALLY_REVIEWED | PARTIAL | PARTIAL | MISSING | PARTIAL |
| Torrent storage | STATICALLY_REVIEWED | STATICALLY_REVIEWED | PARTIAL | PARTIAL | MISSING | PARTIAL |
| TUI/CLI | STATICALLY_REVIEWED | STATICALLY_REVIEWED | PARTIAL | STATICALLY_REVIEWED | PARTIAL | STATICALLY_REVIEWED |

`PARTIAL` includes the legacy core authority or an opt-in backend whose
runtime enforcement remains unvalidated; `MISSING` means no backend or
profile for that role.
