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
| MAIL-4501 / MAIL-4502 | Native and Android mail keep SMTP `AUTH LOGIN` preferred when advertised and allow two-step `AUTH PLAIN` only when advertised; RCPT 250/251/252 are positive. Empty/header-only messages, RFC 2231 single/continued display labels, safe bracketed `http(s)`/`mailto` links, non-exportable PGP/MIME security leaves and safe Android HTML/Reply All projection are part of the bounded contract; no TLS or automatic link opening is claimed. | A maintained provider/TLS contract or new MIME-security class is introduced |
| IRC-4501 / OTR-4501 | `--alt-nick` is a one-shot registration fallback on nickname errors; unknown CASEMAPPING is nonfatal; `CHANTYPES` accepts `#&+!`; queued lines are canceled on peer retirement/self part/kick. New IRCv3 capabilities negotiate only after ACK without retaining host metadata. Libotr poll-generated frames use the bounded validation/fragmentation queue; OTR remains OTRv3 only and allows confirmed nickname changes without plaintext fallback. | IRCv3/OTR protocol scope, provider library or identity policy changes |
| SEC-4507 / Android capability reporting | `CredentialProtection` reports `BLOCKED_BY_PLATFORM` on Android/Linux/BSD where no native credential-store adapter is wired; manifest/XML declarations are not native sandbox evidence. Optional packaging keeps router-only packages independent of mail/IRC/OpenPGP/OTR dependencies. | A validated native credential adapter or packaged component contract is added |
| CONT-4500 | The centralized persistent inventory is `.agents/tracking/MASTER-TODO.md`, integrated with `TASKS.md`, `WORKSTREAMS.md`, `DEPENDENCIES.md`, `TODO.md`, `PROGRESS.md`, `CONTINUATION.md`, `PENDING-VALIDATIONS.md`, `DECISIONS.md` and `BLOCKERS.md`; partial static work remains open until integration and authorized validation. | The tracking format or ownership model is intentionally migrated |

| MAIL-4502 / IMAP folder | A read-only IMAP mailbox is fixed for the run by `--imap-folder NAME`; the UTF-8 display name is bounded and rejects controls, BiDi overrides, wildcards and outer spaces, is serialized as a quoted/escaped IMAP4rev1 modified UTF-7 or rev2 UTF-8 mailbox, always uses EXAMINE-only sessions and exact LIST mailbox validation, and never falls back to POP3 on failure. | A live provider/rev2 ENABLE contract or interactive folder management is added |
| PKG-4501 / OpenPGP packaging | Fedora RPM exposes an opt-in `mail-openpgp` variant replacing plain mail with GPGME 2.3.1+ (<3) and GnuPG 2.4.6+ (<3), conflicting with both mail variants; Nix uses `withOpenpgp` plus `gpgme`/`gnupg`/`pkg-config`; Guix uses `openpgp?` with explicit `gpgme-2`/`gnupg`. Default router-only builds add no provider inputs; Fedora 44 remains blocked on its older GPGME. | Supported provider floors or distribution packaging contracts change |
| PROTO-4502 / LeaseSet parity and I2CP comparator | Pending LeaseSet DatabaseStore replies validate before claiming/restoring a generation; zero identities are rejected; hidden routers answer only their own hash without cache/search leakage; LS1 stores bind the identity to the requested key; I2CP client versions follow Java length-first ordering with overflow failing to the legacy format; LS2/MetaLeaseSet properties require sorted 7-bit ASCII keys/values because Java's non-UTF-8 reserialization cannot verify non-ASCII bytes. | Java wire/property behavior changes or a derived reply-key `0x12` KDF is implemented |
| DOC-4501 / CONT-4505 / DOC-4504 | Human guides live under `docs/` and link only public pages; operational audits, parity/validation registers and internal approval matrices live under `.agents/audits/{feature-parity,interoperability,build-regressions,security,ci}`; source-comment edits remain behavior-neutral and separate from functional fixes. | Documentation publication layout or audit ownership is intentionally changed |

| REL-4501 / CodeQL configuration | On 2026-12-31, with explicit user authorization, GitHub CodeQL default setup was changed to `state=not-configured` so pushes do not start automatic scanning and repository workflows remain manual-only. No advanced CodeQL workflow is committed. Re-enable default setup or add a manual-only CodeQL workflow only through a deliberate policy and checker update. |

Read [the design records](../../docs/architecture/README.md). Permanent
constraints include no desktop JVM, browser administration or clearnet
BitTorrent path. Version pins, CI runners and package availability are
observations that require rechecking. The earlier web console, on-demand
OpenBSD post-pledge worker launch and Python tooling are historical.
