<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Android release signing

This procedure is for maintainers of the Android release workflow. To
install the app, follow [Check the download](user-guide/android/setup.md#check-the-download).

## Identify the product

The [4.3.0 release record](releases/4.3.0.md#public-download-verification)
establishes the published baseline. Compare any future package with that
release before offering an update. The next maintenance candidate is 4.3.1;
its expected version name is `4.3.1` and its expected version codes are base
`4030100`, arm64-v8a split `4030103`, x86_64 split `4030104` and universal
`4030105`. These are preparation targets only: no `v4.3.1` tag, APK, signing
run or validation result exists yet.

| Property | Published 4.3.0 baseline | Expected 4.3.1 candidate |
|---|---|---|
| Application ID | `dev.uhden.i2pd` | `dev.uhden.i2pd` (unchanged) |
| Production split | `arm64-v8a` | `arm64-v8a` (unchanged) |
| Minimum Android API | 29 | 29 (unchanged) |
| Version name and code | `4.3.0` and `4030003` | `4.3.1` and `4030103` (base `4030100`) |
| Public download | `openi2pd-4.3.0-android-arm64-v8a.apk` | Pending publication |
| Signing certificate SHA-256 | `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e` | Same production certificate; pending fresh signed run |

The earlier arm64 version codes were `4020003` for 4.2.0, `4010003` for
4.1.0 and `4000003` for 4.0.0. Keep the signer consistent and increase the
version code for each release. Version 4.3.0 uses base versionCode
`4030000`; splits are `4030003` (arm64-v8a), `4030004` (x86_64) and
`4030005` (universal). The 4.3.1 candidate expects base `4030100` with
splits `4030103` (arm64-v8a), `4030104` (x86_64) and `4030105` (universal).
The published 4.3.0 signed production APK was produced after
protected approval in run `53074670621` with the same certificate. The
release adds static launcher shortcuts, Material 3 high-contrast/OLED
resources and internal-first router storage migration without changing the
package ID or signing identity; device-only rendering, shortcut behavior
and migration validation remain pending.
The package ID determines which installation receives the update. The
Java, AIDL and JNI namespace is `dev.uhden.i2pd.router`.

## Build and sign

The [Android workflow](https://github.com/daviduhden/openi2pd/blob/main/.github/workflows/build-android.yml)
separates the build from the signing job. Review the workflow at the
exact candidate commit. The following steps describe the current source.
Historical runs can have different gates and inputs.

1. Complete [supervisor review](maintainers/continuous-integration.md) for the
   candidate on `main`. Confirm the external environment protections
   before any manual dispatch. The review applies to a single run
   attempt. A rerun needs a new review.
2. Use `sign_release=false` for preliminary validation. The Android build
   covers arm64 and x86_64. The optional `android_ui=true` job uses
   the API 29 x86_64 emulator. A regular unsigned validation run does
   not produce the protected signing input.
3. After the required checks pass, obtain separate signing authorization
   for the unchanged commit. For a fresh production build, select
   `sign_release=true` and leave the three artifact reuse inputs blank.
   The build produces `android-production-unsigned` from the arm64 split.
4. Review the exact producer run, commit and artifact before allowing
   the separate `android-openi2pd-release` environment to release its
   credentials. The signing job requires `main` and a successful
   supervisor result for this attempt. It has `actions: read` permission
   and downloads the artifact by ID without checking out source code.

### Reuse an unsigned artifact

For a signing retry, confirm that the original build succeeded and its
production artifact remains available. The workflow retains that artifact
for seven days. The retry needs the same authorization and environment
reviews as a new signing operation.

Supply `sign_release=true`, the original `unsigned_run_id`, the exact
`unsigned_artifact_id` and the full lowercase `expected_commit`. The
commit must equal the signing run's `main` SHA. The retry skips the build.
Before download the signer checks the repository, workflow path, manual
event, branch and SHA against GitHub's run and artifact records. It
requires the named, unexpired artifact from that run.

If the commit differs, the artifact expired or verification fails, stop
and review the candidate. A later build cannot replace an immutable
release tag's source revision.

### Verify the signed package

The signer verifies the input `SHA256SUMS` and the version, platform,
commit and run in `BUILDINFO`. It rejects an already signed APK, a
debuggable application or an unexpected native ABI. It checks the
package ID, minimum API and version and requires `libi2pd.so`,
`libopeni2pd_irc.so` and `libc++_shared.so`. The build checks ELF segment
alignment separately.

After 16 KiB native ZIP alignment, the signer checks the certificate in
the PKCS#12 store, then signs with APK schemes v2 and v3. It verifies
alignment, both schemes, one matching production signer, package metadata
and unchanged bytes for all three native libraries. The verification command
uses API 24 to exercise v2 alongside v3. The app still requires API 29.

An authorized reviewer can inspect the extracted
`openi2pd-android-release` artifact with Android SDK Build Tools and
GNU coreutils. Run these commands from its directory.

```sh
sha256sum -c SHA256SUMS
apksigner verify --min-sdk-version 24 --verbose --print-certs openi2pd-release.apk
aapt2 dump badging openi2pd-release.apk
zipalign -c -P 16 -v 4 openi2pd-release.apk
```

Compare the signer against a trusted fingerprint. Check the APK digest,
certificate digest, package, ABI, version, repository, revision, run
and attempt IDs and original unsigned artifact ID in
`build-provenance.json`. The workflow emits that record. Independently
check the run and artifact identities before trusting it.

## Assemble the public release

The signing job retains its artifact for seven days. The bundle checksum
list covers `openi2pd-release.apk`, `BUILDINFO`, `LICENSE`,
`LICENSE.i2pd-tools` and `NOTICE`. Inspect the separate certificate and
provenance records too. The signed `BUILDINFO` uses
`platform=android-arm64-signed`.

Follow the [release checklist](releases/RELEASE-CHECKLIST.md) for separate
publication approval. Preserve the verified APK bytes when assigning the
public versioned filename. Generate aggregate `SHA256SUMS` and `SHA512SUMS`
from the final public files. Check each published download against both
manifests and verify the APK signer again. Keep debug, unsigned and test
packages out of release assets.

## Key custody and recovery

Keep the production PKCS#12 store, an encrypted offline backup and the
public certificate under the release custodian's control. Keep the
backup passphrase and keystore password in separate custody. Restrict
the private directory to mode 0700 and private files to 0600. Keep
recovery locations, credentials, key material and backups out of logs,
source trees and build artifacts.

For an authorized recovery, use a new private directory on a trusted
offline system. Set a restrictive umask and decrypt the portable GnuPG
backup through pinentry. Check the decryption result before opening the
restored store. With the PKCS#12 file in that directory, export only the
public certificate and compare its fingerprint with the trusted signer.

```sh
keytool -exportcert -rfc -storetype PKCS12 -alias openi2pd \
  -keystore openi2pd-release.p12 -file restored.pem
openssl x509 -in restored.pem -noout -fingerprint -sha256
```

The signing environment provides `OPENI2PD_KEYSTORE_BASE64` and
`OPENI2PD_KEYSTORE_PASSWORD` as secrets and `OPENI2PD_CERT_SHA256` as
the expected public digest. The store and alias use the same password.
Use a protected input channel for approved secret updates. A mismatched
certificate requires investigation before signing resumes.

## Android Developer Console

Treat developer registration as a separate activity. Follow the
[Android Developer Console guide](https://developer.android.com/developer-verification/guides/android-developer-console)
for the package ID and trusted public certificate. If ownership proof
requires a challenge APK, keep `assets/adi-registration.properties`
and the resulting verification APK in a separately authorized private
process. Do not commit the challenge or include that APK in a release.
Confirm registration with the console itself. A successful signing run
establishes the APK signer only.
