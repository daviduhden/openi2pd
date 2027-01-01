<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: security limitations.

Documents security limitations.

-->

# Security limitations and evidence boundaries

- **No anonymity guarantee**: I2P is not a complete anonymity system. The
  host OS, same-UID processes, misconfigured applications, browser
  fingerprints, accounts, malicious peers, selected reseed/subscription
  operators, configured outproxies and external services can observe or
  disclose information. The router cannot protect an already compromised
  endpoint or an application that leaks outside its tunnel.
- **Core authority**: the router core still combines external network
  access, filesystem reads and persistent writes and holds identity/session
  keys. Optional workers reduce specific risks but do not make the core
  match the target separation, and they do not contain a compromised core.
- **Same-UID boundary**: local processes controlled by the same service
  account are inside the key/data trust boundary. File modes and IPC peer
  checks do not protect against an attacker who already controls that
  account.
- **Platform evidence**: pledge/unveil, seccomp/Landlock/Capsicum,
  AppContainer/LPAC, XPC/App Sandbox, Android isolated services/Keystore
  and service-manager hardening require native runtime tests. Source
  inspection and capability probes are not enforcement evidence.
- **Android**: UI, router and torrent-storage processes may share the
  application UID; the isolated SU3 verifier and other declared services
  have narrower boundaries, but device lifecycle, provider, Keystore and
  backup behavior remain pending device validation.
- **Windows**: AppContainer/LPAC and cross-user/service enumeration,
  named-pipe ACLs, Job Objects and path grants require live Windows tests;
  the Windows OpenPGP helper process boundary is not yet implemented.
- **macOS, FreeBSD and NetBSD**: experimental source/launcher templates
  without a validated native sandbox/XPC or packaged installation claim.
- **Storage and logs**: atomic replacement, permissions and bounded
  redaction cannot make an untrusted filesystem or already-written raw log
  safe. Free-form log text and unlabeled secrets need operator review
  before sharing. No filesystem deletion primitive promises physical
  erasure on copy-on-write, journaled or flash media.
- **Crypto and protocol**: no custom cryptography is introduced; OpenSSL
  and LibreSSL floors and Java 2.14.1 wire interoperability still require
  the manual validation matrix. No runtime guarantee follows from static
  review or a historical CI run.

The available platform and test evidence is summarized in the
[platform guides](platforms/linux.md), [testing plan](../testing.md) and
the published [release records](../releases/4.2.0.md#release-evidence).
Unvalidated behavior remains a limitation rather than an implied
guarantee. See also [logs and privacy](privacy.md) and
[threat model](threat-model.md).
