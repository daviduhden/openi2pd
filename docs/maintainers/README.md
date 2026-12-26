<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Maintaining a distribution

## Scope and dependencies

Compare the last published tag with the proposed revision on `main`.
Review [upstream imports](../upstream-sync.md), notices, tool inventories
and dependency floors. Check consumers of exported CMake targets after
changing providers. Compare [packaging support](../packaging/COMPATIBILITY.md)
with actual package contents, including man pages and service definitions.

## Version and upgrade

The product version in `libi2pd/version.h` drives native version reporting.
Update package recipes and Android version codes separately. Keep every
upgrade code above the corresponding published builds and retain the signing
identity. Protocol, IPC and data format versions have independent contracts.

Exercise both a clean install and an upgrade using disposable identities.
Check file ownership, edited configuration, tunnel keys and partially
downloaded files after restart. Document any conversion and rollback limits
in the release notes. See [operations](../administration/README.md).

## Publication

Follow the [release checklist](../releases/RELEASE-CHECKLIST.md). Use one
validated commit on `main` for every required [CI job](../ci.md).
Record toolchains, inputs, source archive digest, architecture, run and
job for each asset. Repeat archive creation under identical conditions
before claiming reproducibility. Compare final package contents and notices.

Publish an immutable annotated `vX.Y.Z` tag on that commit. Sign it with
the configured identity when available. Do not create release branches.
Verify the APK certificate and package signatures where applicable.
Compute SHA256SUMS and SHA512SUMS over final asset bytes. Download them
again and compare before updating downstream recipes. Preserve prior
releases and issue corrections under a new version.
