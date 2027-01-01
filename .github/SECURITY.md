<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: security policy.

Documents responsible vulnerability disclosure and supported versions.
-->

# Security policy

## Supported versions

Security fixes are developed and integrated on the `main` branch. The
latest published stable release is `4.3.0`; `4.3.1` is the maintenance
release candidate in preparation, pending final validation and publication.
No `v4.3.1` tag or release artifacts exist yet. Subsequent security and
validation changes on `main` remain pending the validation campaign,
including manual visual, Windows and device checks.

| Version / branch | Security updates |
| --- | --- |
| `main` | Yes. Development and security fixes land on `main`. |
| `4.3.1` (preparation) | Maintenance candidate on `main`; security fixes are integrated on `main`. No `v4.3.1` tag or release artifacts exist yet. |
| `v4.3.0` | Latest published stable release. Fixes ship as new immutable `vX.Y.Z` tags on `main`. |
| `v4.2.0` and older versions or tags | No. This repository does not maintain older release lines or version branches. |

Stable versions are identified by immutable annotated `vX.Y.Z` tags on
validated `main` commits. No release or version branches are maintained.

## Reporting a vulnerability

Report security vulnerabilities privately through GitHub Private Vulnerability
Reporting:

<https://github.com/daviduhden/openi2pd/security/advisories/new>

Do not open a public issue, discussion, pull request, or comment for a
suspected vulnerability. Public reports can expose users before a fix or
mitigation is available.

Please include the information needed to reproduce and assess the issue:

- a short summary and the affected component, platform, version, or commit;
- the security impact and the conditions required to trigger it;
- minimal reproduction steps, configuration, or test data;
- logs or crash evidence with private keys, seeds, passwords, tokens, personal
  data, and peer identities removed;
- any suggested fix or mitigation, if known.

Use only your own test router, accounts, and data. Never include live private
keys, keystore passwords, API tokens, or complete credential-bearing protocol
operands in a report, attachment, or proof of concept.

## Scope and external dependencies

The policy covers first-party code in this repository: the router libraries,
daemon, privilege-separation and IPC code, native TUI, I2P torrent engine, Perl
tools, Android application and JNI code, and the build, packaging, and service
definitions. The threat model and subsystem security notes are indexed in
[`docs/security/README.md`](https://github.com/daviduhden/openi2pd/blob/main/docs/security/README.md).

The project depends on external components such as Boost, OpenSSL/LibreSSL,
zlib, MiniUPnPc, ncurses, Gradle, Android Gradle Plugin, AndroidX, Material,
and vcpkg packages. Report vulnerabilities in those projects to their upstream
maintainers. If the issue also affects how OpenI2Pd pins, packages, or
configures a dependency, report it privately to this repository as well. The
maintained dependency floors are listed in
[`docs/dependencies.md`](https://github.com/daviduhden/openi2pd/blob/main/docs/dependencies.md).

## Coordinated disclosure

Maintainers review reports in the private GitHub Security Advisory, confirm
affected and fixed versions, and prepare a fix with focused tests. A public
advisory is published after a fix or mitigation is available. A CVE identifier
is requested when appropriate. No fixed response deadline, bounty, or support
window is promised. Follow the main-only release policy for fixed versions.

Before public disclosure, keep the details private and coordinate timing with
the maintainers through the advisory. The maintainer procedure for private
reports, advisories, CVEs, changelog updates, and preventing sensitive data in
public artifacts is documented in
[`docs/security/vulnerability-management.md`](https://github.com/daviduhden/openi2pd/blob/main/docs/security/vulnerability-management.md).

Published security advisories are listed at:

<https://github.com/daviduhden/openi2pd/security/advisories>

## Secret exposure

If a credential or private key is accidentally committed or included in a log
or artifact, revoke or rotate it immediately. Report the exposure privately and
do not copy the secret value into an issue, advisory comment, commit message,
or test fixture. GitHub secret scanning and push protection are enabled for the
repository; local hygiene rules are documented in
[`docs/security/github-security.md`](https://github.com/daviduhden/openi2pd/blob/main/docs/security/github-security.md).
