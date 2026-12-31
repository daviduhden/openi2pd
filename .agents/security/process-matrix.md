<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent process and capability matrix.
-->

# Process and capability matrix (current source tree)

Status vocabulary follows `TASKS.md`: `IMPLEMENTED`, `STATICALLY_REVIEWED`,
`TESTS_PREPARED`, `CI_PENDING`, `PARTIAL`, `MISSING`, `BLOCKED`,
`NOT_EVALUATED`, `NOT_APPLICABLE`, `VALIDATED`. No row is `VALIDATED`
without an exact authorized manual run.

| Component | Network | Persistent write | Keys | OpenBSD | Linux | FreeBSD | Windows | macOS | Android |
|---|---|---|---|---|---|---|---|---|---|
| Core / supervisor host | Yes | Yes | Yes | pledge/unveil core; partial split; minimal stdio worker channels (only Network grants unix); imsg adapter endpoint-hardened | seccomp/Landlock only in workers; core legacy; cgroup helper static only | partial worker split | normal process + Worker IPC; strict protected-DACL storage root; low-integrity pipe SACL | experimental | app UID; native process |
| Log worker | No | append descriptor or syslog | No | `stdio` pledge; pre-opened append descriptor or `sendsyslog(2)`; no unveil/path promises | seccomp + Landlock; AF_UNIX only for syslog | optional worker path | AppContainer + delegated append handle | missing backend | Android app log policy |
| Router storage worker | No | 4 fixed files | handles fixed key files | unveiled root + storage pledge | seccomp + Landlock root; optional netns | Capsicum rights | AppContainer + delegated handles | missing backend | SAF/native storage path |
| Data storage / private input worker | No | delegated artifacts/roots | private input handles | storage pledge/unveil | seccomp + Landlock root | Capsicum storage worker | AppContainer storage role partially wired | missing backend | app-private storage + SAF |
| Torrent storage worker | No | delegated payload/state | No | precreated reservation slots | opt-in worker profile | Capsicum/partial | AppContainer/partial | missing backend | SAF broker + worker |
| Network worker (SSU2/NTCP2) | Yes | No | session/transient | policy builder only; backend pending | direct UDP/TCP relay roles | partial | AppContainer network role; backend pending | missing | app process sockets |
| Crypto / signer / reseed verifier | No | No | signer key handle | policy builder/reseed verifier | router signer + reseed verifier (opt-in) | partial | LPAC reseed verifier only; signer pending | missing | JNI/native app |
| Admin / TUI | No direct | local prefs only | No | separate client | separate client | separate client | named pipe, 8 clients | local IPC | Views/Service/Binder |
| I2PSnark engine | I2P only | delegated/authorized | torrent/tracker keys | native engine | native engine | native engine | native engine/SAF | experimental | Java 25 Views + native engine; native payload via SAF |

The table records architectural capability, not runtime verification.
`docs/security/process-capabilities.md` and `docs/security/privilege-separation.md`
are the human contracts; update both when a backend changes. Any row with
both external network and general persistent writes is explicitly legacy
and must not be counted as target compliance.
