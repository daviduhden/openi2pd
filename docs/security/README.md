<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents project documentation.

-->

# Security and privacy

I2P routes traffic for applications that use it. Starting the router
does not redirect every program on the device. Accounts, browser
fingerprints and content can still identify a person. Keep a separate
browser profile and check [proxy settings](../user-guide/services.md)
before using it.

## Protect an installation

1. Check the [release files and checksums](../user-guide/install.md)
   before upgrading. An archive digest detects changes relative to the
   list. Verify its origin independently.
2. Limit access to the [data directory](../administration/README.md).
   Back up router and destination keys privately. Treat logs, crash
   dumps and address book history as sensitive.
3. Keep the TUI socket and control interfaces private. A process using
   the daemon account may already have access to its keys. An application
   proxy and an administrative listener grant different privileges.
4. Review the [threat model](threat-model.md) for each worker you enable.
   The core still has network and storage authority. Separate Android
   processes share the app UID and its permissions.

## Report a security problem

Use [GitHub private reporting](https://github.com/daviduhden/openi2pd/security/advisories/new).
Include the affected version, platform and minimal reproduction with
synthetic data. Keep suspected vulnerabilities out of public issues.
See the [security policy](https://github.com/daviduhden/openi2pd/blob/main/.github/SECURITY.md).

## Technical references

- [Vulnerability management and security advisories](vulnerability-management.md):
  private reporting, coordinated disclosure and CVE handling.
- [GitHub security integration](github-security.md): dependency, code,
  secret scanning and administrator configuration status.
- [Full security audit](../security-audit.md): memory safety, concurrency,
  untrusted input, cryptography, findings and fixes.
- [Memory-safety and concurrency audit — 2026-10-18](memory-safety-2026.md):
  confirmed findings, implemented corrections, regressions and residual risks.
- [Privilege separation](../security/privilege-separation.md)
- [IPC protocol](../security/ipc-protocol.md)
- [Process capabilities](../security/process-capabilities.md)
- [Threat model](../security/threat-model.md)
- [TUI/IPC threat model](../tui-ipc.md)
- [OpenBSD configuration and sandbox](https://github.com/daviduhden/openi2pd/blob/main/contrib/openbsd/README.md)
- [OpenBSD dynamic validation checklist](openbsd-validation.md)
- [Windows worker IPC and process policy](windows-worker-ipc.md)
- [Testing plan](../testing.md), including sanitizer and fuzz commands.

On OpenBSD the daemon creates workers before applying the runtime
sandbox. Keep `pledge` and `unveil` enabled when using the TUI. Linux
offers optional network, storage, signer and reseed-verifier roles.
The [4.2.0 release record](../releases/4.2.0.md#release-evidence) lists
Windows, OpenBSD and Android builds alongside the Linux jobs. Check
the individual tests and skips before relying on a particular sandbox,
worker restart path or device behavior.
