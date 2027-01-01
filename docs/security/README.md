<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: security overview.

Documents the public security model, operator hardening and reporting
entry points.

-->

# Security and privacy

OpenI2Pd is an I2P router, not an anonymity guarantee. I2P separates
application traffic from the public Internet, but starting the router
does not redirect every program on the device. Accounts, browser
cookies, fingerprints, application content, malicious peers and a
compromised host can still identify or expose a person. Use a dedicated
browser profile, review [client proxy settings](../user-guide/services.md)
and keep applications away from clearnet fallbacks.

## Security model and objectives

- **Protect identities and keys.** Router, transport, destination and
  service keys belong in a private data directory with restrictive
  ownership and modes. They are not written to logs, ordinary backups or
  public artifacts. Session material is bounded and cleansed where the
  platform provides a reliable primitive.
- **Least privilege.** The daemon and optional workers run as an
  unprivileged account. Opt-in log, storage, transport, signer and
  reseed-verifier roles receive only the capabilities and descriptors
  their contract needs. An available sandbox or worker that cannot
  install its policy fails closed instead of falling back to an
  unrestricted path.
- **Bounded untrusted input.** Wire protocols, persisted records, IPC
  frames, configuration files and management requests are validated with
  explicit sizes, deadlines and state checks. A malformed or ambiguous
  request fails closed and is never replayed as a write.
- **Local administration.** TUI, control and configuration interfaces are
  local or peer-scoped, typed and authenticated where supported. They
  are not a web console and do not expose a generic command or file
  writer.
- **Privacy by default.** The router does not enable telemetry, external
  assets, clearnet fallback or automatic outproxies. `.i2p`, `.b32.i2p`,
  `.b33.i2p` and address-book names resolve through I2P naming rather
  than host DNS.

These objectives are constrained by the current architecture. The router
core still combines external networking, filesystem access and
persistent writes, and it holds most long-term keys. Optional workers
reduce selected risks but are not a full split of the core. Local
processes running as the same account or UID remain inside the trust
boundary. Platform sandboxes require native runtime evidence and are not
proven by source inspection. See [limitations](limitations.md),
[threat model](threat-model.md) and
[privilege separation](privilege-separation.md).

## Protect an installation

1. **Verify updates and downloads.** Obtain releases from the project
   release page and verify the immutable annotated `vX.Y.Z` tag on a
   `main` commit. Compare downloaded files with the release
   `SHA256SUMS` and `SHA512SUMS` manifests and check each matching
   `.BUILDINFO` revision before installation. Verify the Android APK
   certificate separately with `apksigner`. A checksum detects changes
   relative to the published list; it does not replace checking the
   release origin and signing identity. Never reuse checksums from an
   older release.
2. **Limit access to private state.** Restrict the
   [data directory](../administration/README.md) to the service account.
   Back up configuration, router and transport keys, destination keys,
   address-book data, torrent state and optional client preferences
   privately. Treat `i2pcontrol.passwd`, `sybil-analysis/` files, logs,
   crash dumps and address-book history as sensitive. Keep `i2pd.lock`
   with the data directory and preserve ownership and permissions on
   restore. See [secure storage](secure-storage.md).
3. **Harden the service and administration path.** Run the daemon as an
   unprivileged account. Keep the TUI socket, IPC channels and
   I2PControl listener local and private; a process controlling the
   daemon account can already read its keys. Bind SAM, I2CP, torrent RPC
   and proxies only to intended interfaces, enable authentication where
   supported and disable unused services. Do not expose administrative
   listeners to external interfaces or add filesystem rules that omit
   required data, runtime, log or socket paths. See
   [security configuration](configuration.md) and
   [service management](../service-management.md).
4. **Choose worker roles deliberately.** Check the
   [worker prerequisites](../administration/README.md#check-worker-prerequisites),
   [process capabilities](process-capabilities.md) and
   [platform guides](platforms/linux.md) for every role you enable. The
   core still has network and storage authority. The Android UI, router
   and torrent storage processes share the app UID; the optional
   [SU3 verifier](process-capabilities.md#android) requests a separate
   isolated process and still requires device validation.
5. **Treat local applications and listeners as exposure points.** The
   optional Unix [mail client](../user-guide/tunnels.md#optional-local-mail-client)
   sends recoverable credentials through loopback tunnels; check the
   listener owner and destination before connecting. For plaintext IRC,
   [tunnel profiles](../user-guide/tunnels.md) cannot anonymize what is
   typed; review the [OTR policy](../user-guide/irc/README.md#protect-private-messages)
   and compare the full peer fingerprint before sending private
   information. Optional OpenPGP/OTR providers and standalone mail/IRC
   clients have their own platform limits described in
   [process capabilities](process-capabilities.md).
6. **Handle diagnostics and backups carefully.** Logs may reveal
   activity, destinations, paths and peer data. The router filters
   labeled fields such as passwords, tokens, authorization headers and
   cookies before retaining log snapshots; unlabeled secrets, file names,
   identifiers and free-form text can remain. Review every extract and
   redact private values before sharing. See
   [logs and privacy](privacy.md).

Never publish a private key, password, token, keystore or unreviewed log
or artifact. If a credential is exposed, revoke or rotate it immediately
and report the exposure privately rather than copying the secret value
into an issue, commit or advisory.

## Report a security problem

Use [GitHub private reporting](https://github.com/daviduhden/openi2pd/security/advisories/new).
Include the affected version, platform, configuration and a minimal
reproduction with synthetic data. Keep suspected vulnerabilities,
undisclosed incident details and credential-bearing evidence out of
public issues, pull requests, discussions and CI logs. See the
[security policy](https://github.com/daviduhden/openi2pd/blob/main/.github/SECURITY.md)
and the maintainer [vulnerability management](vulnerability-management.md)
procedure.

## Technical references

- [Security architecture](architecture.md): trust boundaries and
  implemented worker split.
- [Vulnerability management and security advisories](vulnerability-management.md):
  private reporting, coordinated disclosure and CVE handling.
- [GitHub security integration](github-security.md): repository scanning,
  dependency review, actions hardening and supply-chain limits.
- [Memory safety and concurrency](memory-safety-2026.md): ownership,
  shutdown, generation and validation guidance for maintainers.
- [Privilege separation](privilege-separation.md)
- [IPC protocol](ipc-protocol.md)
- [Process capabilities](process-capabilities.md)
- [Threat model](threat-model.md)
- [Secure storage](secure-storage.md)
- [Network privacy](network-privacy.md)
- [Security configuration](configuration.md)
- [Security limitations](limitations.md)
- [Platform guides](platforms/linux.md): [OpenBSD](platforms/openbsd.md),
  [Linux](platforms/linux.md), [FreeBSD](platforms/freebsd.md),
  [Windows](platforms/windows.md), [macOS](platforms/macos.md),
  [Android](platforms/android.md)
- [TUI/IPC threat model](../tui-ipc.md)
- [OpenBSD configuration and sandbox](https://github.com/daviduhden/openi2pd/blob/main/contrib/openbsd/README.md)
- [OpenBSD dynamic validation checklist](openbsd-validation.md)
- [Windows worker IPC and process policy](windows-worker-ipc.md)
- [Testing plan](../testing.md), including sanitizer and fuzz commands.

On OpenBSD the daemon creates workers before applying the runtime
sandbox. Keep `pledge` and `unveil` enabled when using the TUI. Linux
offers optional network, storage, signer and reseed-verifier roles with
Landlock, seccomp and capability restrictions. Platform sandbox behavior,
worker restart paths, Android isolated services and Windows
AppContainer/LPAC policies require manual validation on the target
system; the [release records](../releases/4.2.0.md#release-evidence)
and platform guides record the available evidence and its limits.
