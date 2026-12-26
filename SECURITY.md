<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Security reporting.
-->

# Security reporting

Report suspected vulnerabilities through [private vulnerability reporting](https://github.com/daviduhden/openi2pd/security/advisories/new).
Keep private keys, logs, network identities and reproduction details out
of public issues. Share only the minimum sanitized evidence privately.

The [security policy](.github/SECURITY.md) defines supported versions,
disclosure and response. Fixes land on `main`. Version 4.1.0 is the
current stable and security-supported release under the openi2pd name;
version 4.0.0 was the first stable release under this name. No version
branches are maintained; fixes are delivered through new immutable
`vX.Y.Z` tags on validated `main` commits.
The 4.2.0 source version is pending release validation.

## Protect a deployment

Choose an artifact for your platform from the project's release page.
Compare its exact filename and SHA-256 digest with the published inventory.
A matching digest detects changed bytes. Verify the source of the inventory
and the signer independently, especially before replacing an Android app.

Keep administrative listeners local. Restrict key files and backups to
their owner, and stop the router before copying its state. Publishing
a destination or reusing its keys can link activity across sessions.
Review [worker boundaries](docs/security/process-capabilities.md) and
[recovery procedures](docs/administration/README.md) before deployment.
