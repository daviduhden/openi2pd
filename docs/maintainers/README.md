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

## Review a dependency change

1. Locate the declaration, lock or checksum and each consumer. Check the
   [platform floors](../dependencies.md) before updating the dependency.
   A compiler upgrade can also change the selected C++ standard library.
2. Compare the upstream release with the previous pin. Review new license
   terms, removed APIs, minimum runtime versions and transitive dependencies.
   Preserve the source revision and notices for imported code.
3. Reconfigure in a fresh directory. For compiled dependencies, repeat with
   an installed consumer and verify link order, exported targets and runtime
   library discovery. Check the smallest supported configuration separately.
4. For Android, compare Gradle, AGP, NDK, vcpkg and SDK selections with the
   [Android build](../android-modernization.md). Record the APK ABI and DEX
   evidence separately from JVM results.
5. Inspect each changed [distribution recipe](../packaging/README.md).
   Check staged ownership and configuration preservation. Record whether
   the workflow built a release archive or the development checkout.
