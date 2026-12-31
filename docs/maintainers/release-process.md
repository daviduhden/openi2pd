<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Release process

Use this procedure with the [stable release checklist](../releases/RELEASE-CHECKLIST.md)
and [versioning rules](versioning.md). Only artifacts, checksums and run
identifiers that actually exist may be recorded; keep pending work marked
pending.

## 1. Freeze the candidate

1. Record the latest published stable tag, its peeled commit and its asset
   inventory. Use it as the comparison baseline.
2. Confirm the proposed candidate is a single reviewed commit on `main`.
   Record its full SHA and require every validation run to use that exact
   revision.
3. Check repository settings that affect publication: ruleset protection on
   `main`, managed CodeQL configuration, and the protected signing
   environment. Do not change administrator settings as part of release
   preparation unless that change is separately reviewed.
4. Update version metadata, candidate release notes and the checklist only
   for the candidate. Do not claim a stable tag or published asset before
   publication.

## 2. Run the manual validation campaign

All build and test workflows are manual. Dispatch the required workflows on
the frozen commit using the [continuous integration guide](continuous-integration.md);
inspect inputs in each workflow file before dispatch. Results from a previous
candidate, an earlier attempt on different inputs or a historical release do
not validate the new tree.

Required evidence includes:

- **Linux floor and interoperability:** `build-linux.yml` with floor
  toolchains and Java mixed interoperability, covering component install and
  both OpenSSL branches. Inspect isolated mixed-router exchanges in each
  direction and their negative controls.
- **OpenSSL and platforms:** `build-linux-openssl3.yml`,
  `build-linux-openssl4.yml`, `build-openbsd.yml` and `build-windows.yml`
  with warnings-as-errors where supported. Check daemon startup, worker
  admission, installed consumers, terminal tools and Windows Help.
- **Source, sanitizers and contracts:** `validation.yml` with Perl quality,
  all sanitizer lanes, fuzz smoke and source-documentation generation; run
  the focused TSan diagnostic (`crypto-tsan.yml`) separately. Confirm
  mandatory worker cases ran and inspect leak reports.
- **Android:** `build-android.yml` with UI checks and protected production
  signing. For a same-run build and signature leave the unsigned IDs and
  expected commit empty. For separate signing provide
  `unsigned_artifact_id`, `unsigned_run_id` and `expected_commit` together.
  Verify the build and signing runs refer to the same `main` SHA, inspect
  GitHub run and artifact metadata before downloading, and respect the
  protected environment reviewer policy. Verify the arm64 production
  certificate against the previous signed APK.
- **Packaging:** `packaging.yml`, `rpm-distribution.yml`,
  `debian-derivatives.yml`, `arch-artix.yml`,
  `apparmor-reproducibility.yml`, `packaging-metadata.yml` in check mode and
  `homebrew-formula.yml`. Check architecture, install, upgrade, conffile
  behavior, worker permissions and service shutdown. A same-version revision
  test does not verify upgrade from the previous release. Before publication
  the Linux Homebrew formula still tests the previous release.
- **Release and security preparation:** `release-preparation.yml` with its
  long soak option and `security.yml` comparing the previous tag to the
  candidate. Confirm source archive commit, reproducibility, notices, SBOM
  scope and recovery results. Require both upgrade and recovery success
  markers. Check that a non-default bandwidth setting takes effect and that
  configuration, router and transport keys remain intact. Package
  migrations, paused downloads and Android in-place updates remain separate
  checks.

Track experimental Unix port builds, optional bottles and VM-only coverage
separately under the [support matrix](../packaging/COMPATIBILITY.md). Require
positive evidence before advertising enforcing policies, immutable upgrades
or live Java torrent exchanges. Keep failures in required jobs blocking.
Review warnings even in successful jobs, inspect skipped cases and identify
the job, attempt, toolchain and artifact digest for each result. A cancelled
run or a successful job with unexpected skips does not establish coverage.

## 3. Review before tagging

- Review the candidate diff, changelog, upgrade instructions, notices and
  license inventory.
- Obtain independent code, upgrade and artifact review. Resolve critical
  findings before creating the tag.
- Confirm the fix or candidate is merged into the validated `main` commit and
  that no required check is missing or failed.
- Verify remote tag absence and that the working tree is on the planned
  commit.

## 4. Tag, publish and verify

1. Create and sign an immutable annotated `vX.Y.Z` tag on the validated
   `main` commit. Push only that tag. Do not create a release branch.
2. Extract deliverables that correspond to the recorded runs. Match each
   extracted file to its run and `.BUILDINFO`. Inspect contents for private
   keys, passwords, logs, personal data and build leftovers. Preserve native
   package names.
3. Compute `SHA256SUMS` and `SHA512SUMS` over the final asset bytes. Prepare
   a draft release with `gh release create --verify-tag`. Replace pending
   text in the release body with verified results, final asset names,
   limitations and upgrade instructions.
4. Verify the draft, publish it as a stable release, check the latest status
   and download and hash every public file. Verify the signed tag, source
   archive, package signatures and Android certificate separately. Record
   the release URL, tag object and peeled commit, runs, checksums and residual
   risks in the release notes.
5. Use the verified source archive SHA-256 with the metadata workflow in
   write mode only after publication. Review its patch on `main`, validate
   the updated formula and recipes, then synchronize the project tap. Never
   move the release tag to pick up post-publication metadata changes.

## 5. Rollback and superseding releases

Preserve all prior releases and tags. If a release has a defect, publish a
new version with corrected artifacts and notes; do not replace assets or
rewrite a tag. Document rollback by stopping the new software and restoring
matching binaries and an offline backup together. Optional client data,
provider packages, package migrations, Android in-place updates and paused
downloads may need separate backup and verification.

## Sensitive handling

Keep signing keys, keystore passwords and tokens out of tracked files,
examples, fixtures, shell arguments, logs and uploaded artifacts. Use
protected environments and short artifact retention. Report a leaked
credential privately and revoke or rotate it immediately; never copy the
secret value into an issue, commit or advisory.
