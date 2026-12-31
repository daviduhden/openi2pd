<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Reproducible builds, checksums and signing

## What is verified

- **Source archive:** the release-preparation lane creates a source archive
  from the tagged commit and records version, commit and run/attempt in
  `.BUILDINFO`. The archive contains the Git commit identifier, and a second
  independent archive creation can be compared during the release campaign.
  The published [4.2.0 record](../releases/4.2.0.md#release-evidence)
  documents two matching independent archives.
- **Checksums:** release jobs emit `SHA256SUMS` and `SHA512SUMS` over the
  final published asset bytes. They are integrity manifests against the
  published list, not independent signatures or attestations.
- **Provenance records:** binary and package artifacts carry `.BUILDINFO`
  with source commit and run data where the lane emits it. Android signing
  also records `build-provenance.json` and the signing certificate.
- **SBOM:** the manual Security workflow exports the dependency-graph SPDX
  document. It covers supported manifest ecosystems, not CMake system
  libraries or all packaging inputs, and is not a complete C++ dependency
  SBOM.

## What is not claimed

Binary reproducibility across toolchains, signers or runners is **not
claimed**. Several manual lanes intentionally track moving compiler or
Homebrew/runner packages; the vcpkg checkout, Docker base tag and optional
static image digest are pinned separately from package changes. A matching
source archive digest does not imply matching compiled bytes, and a package
build does not prove the contents of every binary. No SLSA provenance,
Artifact Attestation or independent SBOM signature is published. Review the
[GitHub security integration](../security/github-security.md#supply-chain-evaluation)
before introducing attestations.

## Verifying a release

1. Verify the annotated tag signature and that the tag peels to the
   expected `main` commit:

   ```sh
   git tag -v vX.Y.Z
   git rev-parse vX.Y.Z^{}
   ```

2. Download the release assets and both checksum manifests. Compare each
   downloaded file before extraction:

   ```sh
   sha256sum -c SHA256SUMS
   sha512sum -c SHA512SUMS
   ```

   On Windows PowerShell, compare `Get-FileHash -Algorithm SHA256` and
   `Get-FileHash -Algorithm SHA512` values against both manifests.

3. Compare each asset's `.BUILDINFO` commit with the tagged commit. Do not
   use checksums from another release.
4. Verify the Android APK with the production certificate and check the
   expected v2/v3 signatures:

   ```sh
   apksigner verify --verbose --print-certs openi2pd-<version>-android-arm64-v8a.apk
   ```

   Compare the certificate SHA-256 with the value published in the release
   notes and previous release. Verify the package name, version name, version
   code and ABI from the same APK metadata.
5. Verify tag, source archive, package signatures and APK certificate
   separately; each proves a different property. A checksum alone does not
   establish who built an artifact.

## Signing practices

- Tags are annotated and signed with the configured maintainer identity when
  available. Record the tag object and peeled commit in release notes.
- Production Android signing runs in a protected GitHub environment with a
  required reviewer and branch policy, isolated from build steps. Signing
  secrets stay scoped to that environment and never appear in tracked files,
  logs, examples or artifacts.
- A separate signing run consumes one explicitly selected unsigned artifact
  and verifies its source commit, run and artifact ID. Signing must not
  rebuild a different revision. Keep uploaded artifacts short-lived and
  inspect them before publication.
- Publish checksum manifests over final asset bytes only. After publication,
  download every asset again and verify the published manifests match;
  record the downloaded asset count and coverage in the release notes.

## Reproducing source archives

Use `git archive` on the verified tag commit without untracked files or
local substitutions. The release workflow adds the project prefix and
embeds the commit identifier. If comparing two archive creations, run both
from clean exports of the same commit with the same tool and compression
settings and record the toolchain. If they differ, inspect entry order,
timestamps, file modes or added files rather than updating checksums to hide
the difference.
