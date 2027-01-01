<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Security policy.
-->

# Security policy

## Supported versions

Security fixes are developed and integrated on `main`. The latest published
stable release is **4.3.0**; it is the current security-supported release.
The development tree identifies itself as **4.3.1**, a maintenance release
candidate in preparation and pending final validation and publication. No
`v4.3.1` tag or release artifacts exist yet. The published 4.3.0 release
included the static security and storage hardening (including Linux
cgroup/namespace wiring, Windows desktop session shutdown, immutable
I2PControl TLS leaves and JSON-RPC validation, mail/TUI memory wiping and
Android internal-first storage migration). Subsequent fixes on `main` and
the 4.3.1 candidate are not validated as a release until the manual campaign
completes.

| Version or branch | Security updates |
|---|---|
| `main` | Yes. Development and security fixes land on `main`. |
| `4.3.1` (preparation) | Maintenance candidate on `main`; security fixes are integrated on `main`. No `v4.3.1` tag or release artifacts exist yet. |
| `v4.3.0` | Latest published stable release. Fixes ship as new immutable `vX.Y.Z` tags on validated `main` commits. |
| `v4.2.0` and older tags or versions | No. Older release lines and version branches are not maintained. |

Stable releases are identified by immutable annotated `vX.Y.Z` tags on
validated `main` commits. The repository does not maintain release or
version branches. Version 4.0.0 was the first stable release of the project.

## Report a vulnerability

Report suspected vulnerabilities privately through
[GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new).
Do not open a public issue, discussion, pull request or comment for a
suspected vulnerability.

Include the information needed to reproduce and assess the problem:

- a short summary and the affected component, platform, version or commit;
- the security impact and conditions required to trigger it;
- minimal reproduction steps, configuration or synthetic test data;
- sanitized logs or crash evidence with private keys, seeds, passwords,
  tokens, personal data and live peer identities removed;
- any suggested fix or mitigation, if known.

Use only your own test router, accounts and data. Never include live private
keys, keystore passwords, API tokens or complete credential-bearing protocol
operands in a report, attachment or proof of concept. Keep suspected
vulnerabilities out of public reports.

## Coordinated disclosure

Maintainers review reports in the private GitHub Security Advisory, confirm
affected and fixed versions, and prepare a fix with focused tests. A public
advisory is published after a fix or mitigation is available. A CVE
identifier is requested when appropriate. No fixed response deadline,
bounty or support window is promised. Published advisories are listed at
<https://github.com/daviduhden/openi2pd/security/advisories>.

Before public disclosure, keep details private and coordinate timing with
the maintainers through the advisory. The maintainer procedure is documented
in [vulnerability management](docs/security/vulnerability-management.md).
The repository policy at [`.github/SECURITY.md`](.github/SECURITY.md) mirrors
these version and reporting rules.

## Scope and external dependencies

This policy covers first-party code in this repository: the router
libraries, daemon, privilege-separation and IPC code, terminal interface,
native BitTorrent engine, Perl tools, Android application and JNI code, and
the build, packaging and service definitions.

The project depends on external components such as Boost, OpenSSL/LibreSSL,
zlib, MiniUPnPc, ncurses, Gradle, Android Gradle Plugin, AndroidX, Material
and vcpkg packages. Report vulnerabilities in those projects to their
upstream maintainers. If the issue also affects how OpenI2Pd pins, packages
or configures a dependency, report it privately here as well. The maintained
dependency floors are listed in [docs/dependencies.md](docs/dependencies.md).

## Secret exposure

If a credential or private key is accidentally committed or included in a
log or artifact, revoke or rotate it immediately. Report the exposure
privately and do not copy the secret value into an issue, advisory comment,
commit message or test fixture. GitHub secret scanning and push protection
are enabled for the repository; local hygiene rules are documented in
[docs/security/github-security.md](docs/security/github-security.md).

## Protect a deployment

### Verify downloads and upgrades

Choose an artifact for your platform from the project's
[release page](https://github.com/daviduhden/openi2pd/releases). Compare its
exact filename and SHA-256/SHA-512 digest with the published `SHA256SUMS`
and `SHA512SUMS` inventory before extraction. Check the matching
`.BUILDINFO` revision and the signed tag where available. Verify the source
of the inventory and the signer independently, especially before replacing
an Android app. A matching digest detects changed bytes; it does not by
itself prove who produced them.

Do not reuse 4.2.0 or 4.3.0 checksums or Android signatures for 4.3.1
candidate builds. The Android package ID remains `dev.uhden.i2pd`; updates
require the same package ID, production signing identity and a newer version
code. The pending 4.3.1 candidate is not a published release.

### Protect keys, state and local access

Run the daemon as an unprivileged account. Restrict key files, configuration,
backups and the data directory to their owner (`0700` directories, `0600`
secret files). Stop the router before copying its state, preserve ownership
and permissions, and keep one writer per data directory. Keep the zero-length
`i2pd.lock` file in place while a process may be active; never delete it or
replace individual key files to force regeneration. Restore a consistent
private backup after a failure.

Publishing a destination or reusing its keys can link activity across
sessions. Treat `i2pcontrol.passwd`, operator-provisioned I2PControl TLS
certificate/key leaves and opt-in `sybil-analysis/` files as private
secrets and never place them in logs, issues or package artifacts. In the
published 4.3.0 release and current 4.3.1 development tree, provisioned
I2PControl TLS leaves are immutable input and Android router data defaults
to app-internal storage with a one-time validated migration from a legacy
external directory; back up router keys before clearing app storage and keep
the existing installation until migration status is verified. Device and
runtime validation remain pending.

Keep administrative listeners local: the TUI IPC endpoint is a mode `0600`
Unix socket or a protected Windows named pipe, and the HTTP administrative
console has been removed. Keep I2PControl, SAM, I2CP, BOB, torrent JSON-RPC
and local application listeners loopback-only unless a separate protected
access plan exists. A non-loopback SAM or I2CP listener must use loopback or
enable both authentication and TLS before upgrading. Use unique credentials
and keep secrets out of shell history and command-line arguments.

### Understand trust boundaries

Optional privilege-separation workers, sandbox policies and typed IPC reduce
the authority of specific processes. They are opt-in and platform-dependent;
the router core still retains network access, persistent writes and
long-term keys, and a compromised core is not contained by the workers.
Processes running under the same account or UID remain inside the key trust
boundary. On Android, the UI, router and torrent storage processes share the
application UID; the optional isolated SU3 verifier has a narrower boundary.
On Windows, optional native mail/IRC clients and providers are
source-reviewed only and are not release-packaged; Windows OpenPGP currently
runs in-process rather than in a separate helper process.

Do not disable, broaden or make permissive a mandatory sandbox policy
(`pledge`/`unveil`, AppArmor, SELinux, seccomp/Landlock, AppContainer or
equivalent) to work around a path, account or configuration error. Fix
ownership, permissions or paths instead.

### Protect logs, diagnostics and backups

Logs, crash dumps, screenshots and backups can reveal activity, addresses
and configuration. The router filters known credential fields before
retaining log snapshots, but unlabeled secrets, file names, identifiers and
free-form text can remain. Review each excerpt locally, replace private
values with placeholders and share only the minimum sanitized evidence. See
[logs and privacy](docs/security/privacy.md).

## Security documentation

- [Security and privacy overview](docs/security/README.md)
- [Threat model](docs/security/threat-model.md)
- [Security configuration](docs/security/configuration.md)
- [Secure persistent storage](docs/security/secure-storage.md)
- [Network privacy](docs/security/network-privacy.md)
- [Security limitations and evidence boundaries](docs/security/limitations.md)
- [Process capabilities and OS policies](docs/security/process-capabilities.md)
- [Privilege separation](docs/security/privilege-separation.md)
- [Worker IPC protocol](docs/security/ipc-protocol.md)
- [Security architecture](docs/security/architecture.md)
- [TUI and IPC](docs/tui-ipc.md)
- [Vulnerability management](docs/security/vulnerability-management.md)
- [GitHub security integration](docs/security/github-security.md)
- [Memory-safety and concurrency audit](docs/security/memory-safety-2026.md)
- [Administration and recovery](docs/administration/README.md)
- [Installation and upgrade safety](docs/user-guide/install.md)
- [4.3.0 release notes](docs/releases/4.3.0.md) and
  [pending 4.3.1 candidate notes](docs/releases/4.3.1.md)
