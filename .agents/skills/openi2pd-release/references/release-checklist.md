<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: release checklist.
-->

# openi2pd release checklist

Use this checklist for every stable `vX.Y.Z` release. The coordinator owns
all Git and GitHub operations; ordinary edits remain static and validation
runs only in manually dispatched GitHub Actions.

## 1. Freeze and version check

- Confirm `git branch --show-current` is `main`, `origin` is the intended
  fork, and no `vX.Y.Z` tag or release already exists for this version.
- Confirm `libi2pd/version.h` is the single product version source and that
  derivative metadata matches: CMake, Android, Windows resources/installer,
  man pages, `i2pdctl`, Debian (`debian/changelog`), RPM (including
  `contrib/rpm/source.sha256`), Arch/Artix `PKGBUILD`/`.SRCINFO`, OpenBSD
  port, changelog/release notes and security policy. Run
  `perl tools/scripts/update-packaging-metadata.pl --check` and update the
  canonical and tap Homebrew formula plus `source.sha256` from the verified
  published source asset with `--write`/`--tap-formula` only after
  publication; update the tap formula in
  <https://github.com/daviduhden/homebrew-openi2pd>. Keep package/technical
  names `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and `i2pd-doc`
  (RPM) and `openi2pd` names with conflicts/provides on Arch/Artix; preserve
  `/etc/i2pd`/`/var/lib/i2pd`/`/run/i2pd`/`/var/log/i2pd`/`/usr/share/i2pd`
  and never introduce `/etc/openi2pd` without a migration. Never invent
  checksums or move historical records. Review
  `docs/packaging/COMPATIBILITY.md` status vocabulary and
  `docs/packaging/REPRODUCIBILITY.md` limits; mark all new packaging
  Implemented / static and Pending CI until fresh manual runs pass.
- Confirm the I2P protocol version, network ID, IPC version, persisted
  formats, ABI/SOVERSION and dependency versions were not changed merely
  for the product bump.
- Update release notes, changelog, readiness register, tracking files and
  relevant skills. Record which CMake/C++ compiler, OpenSSL/LibreSSL,
  Android and packaging inputs are expected. Use exact `OpenI2Pd` in current
  release titles, new release notes, changelog entries, visible labels,
  localized strings/store metadata and man-page visible prose; preserve
  original spelling in historical release notes, changelog entries, audit and
  provenance records, prior tags and artifacts, keep technical identifiers
  and package/artifact names unchanged, never global-replace lowercase
  `openi2pd`, and leave the supplied vector wordmark artwork unchanged.
- Current release state: OpenI2Pd 4.3.1 is latest published from signed
  annotated tag `v4.3.1` (object
  `8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) on validated main commit
  `ee73c813d375ebc586ac343dd6498cc00b90d658`; all 18 required manual
  workflows plus automatic CodeQL `53280121217` passed and 104 public assets
  were verified. The previous `v4.3.0` remains immutable at tag object
  `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. Post-publication metadata
  write `53299564819` updated Arch/Artix/Homebrew/RPM pins on `main` above
  `3d8f7e374` without moving either tag; post-publication recipe/formula/tap
  validation passed under `VALIDATION-4542` on `942358557` (packaging-metadata
  `53302581219`, Homebrew `53302644514`, Arch/Artix `53321324171`, Fedora
  `53303921190`) and tap commit `4337827` (`53302665808`). Do not present
  preparation or unrun validation as publication or dynamic evidence.
- For 4.3.1, optional Windows mail/IRC clients remain source-only and
  unstaged by the Windows release helper; ReactOS/FreeDOS remain excluded
  from release artifacts. Manual visual/PE-resource/installer, device-only
  Android and optional VM/clean-chroot/lifecycle/piuparts checks remain
  pending. GitHub-managed CodeQL default setup is enabled (restored
  2027-01-02 with explicit user authorization for `actions`, `c-cpp`, `go`,
  `java-kotlin` and `ruby`, default query suite); record and review automatic
  CodeQL runs/alerts separately from manual validation. Repository-owned
  workflows remain manual-only; future dispatch still needs per-prompt
  authorization and exact-SHA evidence. Record blocks instead of bypassing
  protections.
- Historical 4.3.0 metadata: Arch/Artix stable recipes, the Linux Homebrew
  formula and `contrib/rpm/source.sha256` were updated to the verified 4.3.0
  archive by metadata run `53097192859`; post-release commit `4aed8768c`
  passed packaging-metadata `53098103552`, Homebrew `53098398827`, Arch/Artix
  `53098420079` and Fedora `53098443070` validation, and the tap was
  synchronized at `961eda9e565704097937ad268c14cd5a29733c4d` with run `53114167482`.

## 2. Commit and publish the candidate

- After explicit authorization in the active prompt for that commit
  operation, review `git status`, stage only release work, inspect `git diff
  --cached --check`, verify no secrets or generated artifacts, and create
  small coherent commits using the configured user identity. Do not add agent
  authorship or co-author trailers; authorization does not carry over.
- Before any authorized push, check
  `gh api repos/<owner>/<repo>/code-scanning/default-setup` read-only; GitHub-managed CodeQL default setup is enabled (restored 2027-01-02 with explicit user authorization for `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`, default query suite). Automatic push/schedule CodeQL runs are expected repository security scanning and must be recorded and reviewed; repository-owned workflows remain manual-only. Push only `main` with a normal fast-forward push (`git push origin main`) after explicit active-prompt authorization. Never force-push, create a version branch or rewrite published history.
- Record the exact candidate SHA and leave `main` at that SHA while
  validation runs.

## 3. Manual validation matrix

Dispatch only on the published candidate SHA (`--ref main`), check the
head SHA in every run and inspect successful-step warnings as well as
failed jobs. The required lanes are:

- `Linux` with `linux_floor_toolchains=true` (GCC 13/Clang 17 floor,
  component/consumer package and Java interoperability).
- `Linux OpenSSL 3.x` and `Linux OpenSSL 4.x` (GCC and Clang).
- `OpenBSD` with `warnings_as_errors=true` where strict diagnostics are
  required (OpenBSD 8.0, Clang 22.1.6, LibreSSL 4.4.0, CTest,
  unprivileged credential checks, POSIX Make and staged install/port tree).
- `Windows` with `warnings_as_errors=true` (MSYS2/Clang64 full graph and
  tests, MSVC TUI/API/install and CHM).
- `Android` (arm64/x86_64 unit/Lint/APK, JNI/Javadoc; `android_ui=true`
  for API 29 emulator evidence; `sign_release=true` only through the
  protected release environment; only the authorized signed arm64 APK is
  a production asset unless the signer is explicitly extended and checked).
- `Validation` with `perl_style=true` (source-docs, skills-static, Perl
  quality, ASan+UBSan, UBSan, TSan and fuzz smoke).
- `Packaging and service validation` (services, Debian packages,
  lintian/autopkgtest, conffile/remove/purge, static musl and container),
  `Fedora RPM and Atomic validation` (SRPM/RPM/rpmlint/Mock, SELinux
  policy compile, Fedora Cloud systemd/SELinux/upgrade VM and bootc/
  rpm-ostree VM), `Homebrew formula validation` (Linux source build,
  audit, test, linkage and optional bottle artifacts) and `Packaging
  metadata validation and update` (workspace check only, including
  Arch/Artix PKGBUILD/.SRCINFO). Arch/Artix `makepkg`/clean-chroot/pacman,
  Devuan SysV/Excalibur, Ubuntu universe/`.ddeb`, AppArmor enforcing and
  Artix init variants have no passing manual lane yet and remain Pending
  CI; do not publish packages, bottles, images or repositories.
  Historical runs `51415543068`/`51415543679`/`51415564251` failed and
  `51415543404` validated only metadata; never reuse those outcomes as
  tag evidence.
- `Release preparation` (reproducible source archive and recovery soak
  with `long_soak=true`).
- `Security` on the intended range and `Instrumented OpenSSL TSan
  diagnostic`.
- `Agent Knowledge Validation`.

Any failed or skipped mandatory gate blocks the tag unless a documented,
unrelated external limitation is recorded and rechecked. Never use
`continue-on-error`, suppress warnings, delete tests or alter timeouts to
obtain green runs.

## 4. Tag only the validated commit

- Confirm `main` and `origin/main` both equal the validated SHA and that no
  later commit exists. Confirm the exact commit contains the release
  version and notes.
- Verify signing configuration is intact. Create an annotated signed tag
  on that exact SHA (`git tag -s vX.Y.Z SHA -m "openi2pd X.Y.Z"` when
  signing is configured; `git tag -a` also honours `tag.gpgSign=true`),
  verify it (`git tag -v vX.Y.Z`), and publish only that tag
  (`git push origin refs/tags/vX.Y.Z`). Never use blind
  `git push --tags`.
- Do not create a branch, move the tag, replace a published tag or reuse an
  old version number.

## 5. Generate final distribution artifacts

Run the platform build workflows from `main` at the tagged SHA (not from
the tag ref, because staging binds `refs/heads/main`) and download only
artifacts from those exact runs. Every bundle must carry `BUILDINFO` with
version, commit, platform, source epoch, run and attempt; include `LICENSE`,
`NOTICE`, `LICENSE.i2pd-tools` and applicable runtime licenses. Build only
platforms and architectures actually covered by the maintained CI matrix:

- Linux x86_64: component install tree and Debian/static packages from CI.
  Document external runtime requirements; never silently bundle or replace
  system libraries.
- OpenBSD amd64: staged install tree, rc.d/service example, licenses and
  port recipe.
- Windows x86_64: `.zip` archive of the MSYS2/Clang64 install tree with
  verified runtime DLLs, runtime-licenses, offline CHM and config samples;
  add an installer only if its maintained CI path exists. The x86
  source-build path is not a maintained release artifact unless a CI lane
  actually builds and verifies it. For a post-publication rebuild, pass
  `source_ref` equal to the full lowercase SHA of the tagged commit and verify the
  staged archive and BUILDINFO retain that commit.
- Android: signed production APK(s) verified against the expected
  certificate and version/ABI metadata, plus provenance JSON and checksums.
  Keep unsigned and debug APKs out of release assets. Reuse an unsigned
  artifact only when its run and the signing dispatch share a main SHA.
  A changed workflow requires a fresh build and validation.
- Source archive, SPDX SBOM where available, aggregate `SHA256SUMS` and
  `SHA512SUMS`, and any authorized signature files. Workflows produce
  per-bundle checksums only; compute both aggregate manifests from the
  exact final downloaded files during release assembly and verify every
  entry before upload. Never copy unpublished or assumed digests.

Unpack, inspect and re-archive without modifying binary contents when
clean release names are required. Recompute SHA-256 and SHA-512 over the
exact final files and verify every entry before upload. Preserve the
original CI artifact identity in provenance or release notes.

## 6. Draft and publish the GitHub Release

- Create a draft release for the tag with the title `OpenI2Pd X.Y.Z` and
  the reviewed release notes (`gh release create vX.Y.Z --verify-tag
  --title "OpenI2Pd X.Y.Z" --notes-file RELEASE.md --draft`).
- Upload the verified assets, inspect the remote asset list, and verify
  that remote digests match `SHA256SUMS` and that expected signatures and
  APK certificates match. Never overwrite artifacts of an already
  published release without re-verifying provenance and integrity.
- Publish as a normal latest stable release only after all checks pass:
  `gh release edit vX.Y.Z --draft=false --prerelease=false --latest`.
- Verify `gh release view vX.Y.Z` and `gh release list`: public, not draft,
  not prerelease, latest, tag points to the validated SHA, all assets are
  present and download links work.

## 7. Post-publication records

Record the release URL, tag, exact SHA, run links, artifact names,
checksums, provider/platform coverage, skipped/omitted items, remaining
limitations and confirmation that no new branch was created. Update
`.agents/tracking/PROGRESS.md`, `.agents/tracking/TODO.md`, `ROADMAP.md`, `docs/ci.md` and the readiness
register on `main`; do not move the published tag. Future fixes follow a
new `vX.Y.(Z+1)` release on `main`.
