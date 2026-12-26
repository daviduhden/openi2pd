<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Build regressions.
-->

# Build and runtime regressions

## 4.2.0 release gates

Track [TF-1010](ci/TEST-FAILURES.md) through the repeated sanitizer
failure and the subsequent lifetime correction. The Android service
fixture and Homebrew Linux ARM64 exit 132 also require fresh evidence.
A successful install does not establish that the installed command ran.

## December 26 static follow-up

- AND-DEC26 corrects the [Android service fixture](ci/TEST-FAILURES.md).
- BREW-DEC26 adds [ARM64 process evidence](ci/RUNTIME-ERRORS.md).
  The cause remains open.
- LS-DEC26 found two compile risks by inspection on fd7241f7f.
  The vector assignment in Destination passed a pointer and a length
  to an iterator-pair overload. The blind-cache and encrypted freshness
  fixtures used SecureBytes outside its namespace. Use the owning type
  throughout lookup and qualify the test references. Rebuild all native
  lanes before claiming a compiler result.

Use this index with the cumulative [compiler errors](ci/COMPILATION-ERRORS.md),
[compiler warnings](ci/COMPILATION-WARNINGS.md), [build patterns](ci/COMPILATION-PATTERNS.md),
[runtime errors](ci/RUNTIME-ERRORS.md), [test failures](ci/TEST-FAILURES.md)
and [regression patterns](ci/REGRESSION-PATTERNS.md). Preserve original paths
and revisions in historical observations. Append a result only for the
configuration that exercised the change.

## December 22, 2026

The observed revision is [138364f51e7ac1a7e8af34e6996d98e655c215c1](https://github.com/daviduhden/openi2pd/commit/138364f51e7ac1a7e8af34e6996d98e655c215c1).
All corrections below await manual CI on the successor revision.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| BUILD-041, confirmed by CI | In tests/test-ntcp2-session-confirmed-payload.cpp lines 208 and 336, a helper's local using directive did not reach main. Byte spans and pointers cannot resolve the transport namespace. | Qualify both overloads. Check that truncated frames clear a prior RouterInfo length. Rebuild and run the test on each platform. |
| CI-1383, confirmed by CI | [Perl quality](https://github.com/daviduhden/openi2pd/actions/runs/51168914047/job/158033365910) passed Test::More. Artifact 17593483241 reports a negated match inside unless at tools/scripts/check-workflows.pl line 601. | Extract a positive JUnit operand check. Exercise ctest.exe, missing paths, empty quotes, redirects and command separators in tools/tests/maintenance-checkers.t. |
| ANDROID-1383, confirmed by CI | [Android Lint](https://github.com/daviduhden/openi2pd/actions/runs/51168935674/job/158033442276) reported MissingQuantity at values-es/strings.xml lines 264, 478, 504 and 791. The locale checker prohibited the required many category. | Supply many in all four plurals. Check both synthetic producers, missing many, unsupported few and the million-count display on device. Native Spanish retains two forms. |
| NET-1383, confirmed by static review | libi2pd/NTCP2.cpp merged short Options into fresh defaults. A default fixture could not detect the lost input snapshot. | Preserve the supplied policy for short Options. Check nondefault input, absent Options and malformed suffix separately. |
| IPC-1383, confirmed by static review | TorrentStorageWorker and Supervisor accepted mismatched operations on same-ID errors. Diagnostic detail came from the worker. | Match operation, ID and nonzero error code in Protocol.h and all storage consumers. Check configuration body, wrong type, stale ID and trailing data in the protocol and source contracts. |
| TUI-1383, confirmed by static review | TuiServerCommon reset submission IDs on restart. A delayed waiter could retire another command. TerminalUnix forwarded raw malformed and control bytes. | Publish only after thread creation, keep sequence identity across restarts and check before consuming results. Witness queue occupancy, restart and verify fresh results. Apply the same control mapping to layout and output. |
| CI-1383, confirmed by static review | A sanitizer upload path alone satisfied the checker even when the image was absent from the hash loop. A failed early object also blocked independent compilation. | Check both inventories independently. Retain the five additional regression images and use Ninja keep-going only on explicit Ninja builds. Preserve failing status, original timeouts and CTest gates. |
| ANDROID-1383, preventive migration | Java, AIDL and JNI names are embedded in build inputs, generated headers, tests, XML, reports and shrinker rules. Su3Bridge uses literal native lookup. | Move six source roots under dev/uhden/i2pd, preserve the router suffix and installation ID, check package paths and retain the bridge. Revalidate both ABIs, Javadoc, Lint, device and JVM results. Shrinking remains unvalidated. |

## Configuration evidence

BUILD-041 stopped twelve jobs before their full suites. The numbers below
are job IDs within each linked run. Earlier green comparisons apply only
to matching inputs.

| Run | Evidence on 138364f51 | Earlier comparison |
|---|---|---|
| [Linux](https://github.com/daviduhden/openi2pd/actions/runs/51168919627) | GCC 13 158033382266, Clang 17 158033382433 and reduced 158033382504 failed. Installation and both Java jobs passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860472205) for full floors. [9884a3053](https://github.com/daviduhden/openi2pd/actions/runs/51149439113) predates the reduced job, which has no green baseline in the sample. |
| [OpenSSL 3](https://github.com/daviduhden/openi2pd/actions/runs/51168925664) | Clang 158033405470, GCC 158033406202 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860477886) |
| [OpenSSL 4](https://github.com/daviduhden/openi2pd/actions/runs/51168931012) | GCC 158033421372, Clang 158033421876 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860483251) |
| [OpenBSD 8.0](https://github.com/daviduhden/openi2pd/actions/runs/51168939372) | LibreSSL 158033457468 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860488255) |
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/51168944028) | MSYS2 158034382896 failed. MSVC 158033478178 canceled. Manual 158033477627 passed. | [92cd75e73](https://github.com/daviduhden/openi2pd/actions/runs/50918152805) |
| [Validation](https://github.com/daviduhden/openi2pd/actions/runs/51168914047) | TSan 158033366003, ASan+UBSan 158033366231, UBSan 158033366394 failed at compilation. Fuzz, source docs and static job passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860503916) |

Validated by CI on the observed revision only were [Android](https://github.com/daviduhden/openi2pd/actions/runs/51168935674)
including 75 API 29 tests without skips, [packaging](https://github.com/daviduhden/openi2pd/actions/runs/51168949508),
[agent maintenance](https://github.com/daviduhden/openi2pd/actions/runs/51168908917)
and the [focused instrumented OpenSSL test](https://github.com/daviduhden/openi2pd/actions/runs/51168955874).
The earlier [terminal type error](https://github.com/daviduhden/openi2pd/actions/runs/51162563279)
was cleared at compilation. The previous [Android overload failure](https://github.com/daviduhden/openi2pd/actions/runs/51162574397)
was cleared before the namespace migration.

External or infrastructure findings include runner Landlock ABI 8,
MSYS2 package notices, DEP-8 force-yes, AGP setVisible, protobuf Unsafe
and upstream Java deprecation and native access warnings. No suppression
was added. MSVC completion, macOS and 32-bit coverage, the new Binder
descriptors and long-running queue behavior remain open. No sanitizer
stack or runtime crash was established by the compile failures.

## December 22, 2026 follow-up on 4984bc2bf

The observed revision is [4984bc2bfc43376b9e6171512c881e6cfc9a3439](https://github.com/daviduhden/openi2pd/commit/4984bc2bfc43376b9e6171512c881e6cfc9a3439).
All corrections below await manual CI on the successor revision; no
local compilation, test execution, sanitizer run or package run was
performed.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| BUILD-042, confirmed by CI | Newly reached test translation units had unqualified `RouterPublicationTestAccess`/`DATABASE_STORE_*`; a void `SetEnabled()` assertion; `original` used before declaration and ambiguous `\x..A` hex escapes; MinGW `near` macro collision and missing `NLM_CONNECTIVITY_*_LOCAL`; MSVC C4456 in `TuiProtocol.h`; GCC array-bounds on `tampered.back()`; GCC array-bounds warning in `NTCP2BlockReader::Next()`. | Qualify test symbols, assert the observable private-comment state, move the fixture declaration and split hex literals, rename `nearLimit` and use universally declared subnet bits, rename inner TUI locals, guard nonempty vectors before `back()`, and make the block reader check bounds before forming a header view. Add the NTCP2 nonzero-cursor regression. Rebuild and run all native lanes. |
| CI-4984, confirmed by CI and static review | Perl::Critic reported `record` as ambiguous in `check-workflows.pl`; the workflow checker consumed only the first line of a continued sanitizer image loop, accepted redirection tokens as JUnit paths, and did not require `set -euo pipefail` on the identity step; the symbolizer test was always true and `LD_LIBRARY_PATH` gained a trailing empty component. | Rename the checker variable, join shell continuations for the loop parser, reject FD/embedded redirections in JUnit operands, require the identity-step shell guard and upload directory, check the resolved clang path, and use conditional `:+` path joins. Extend the negative fixtures and re-run Perl quality/static checks. |
| IPC-4984, confirmed by static review | `StorageRequestSequence::Cancel` let a lower future ID overwrite a pending higher cancellation; stale IDs in TorrentStorage/RouterStorage did not charge the violation budget; authorized flat DHT metadata could be written/read but not removed; reply handlers classified descriptor presence from stale `fd` values after closing. | Retain the first live cancellation, charge stale replies consistently, pass the authorized-DHT predicate to metadata removal, and capture descriptor presence before closing/resetting. Add sequence and delegated DHT removal regressions. |
| BUILD-4984, confirmed by static review | The linked OpenSSL probe omitted `EVP_EC_gen`, hostname setters and SipHash; the exported package config treated a linked `Boost::Container` as optional; fixture/interop helper executables lacked assertion preservation; the static RPM omitted bundled third-party notices. | Reference every selected linked OpenSSL capability, export `Boost::Container` as a required component when the producer links it, enable test assertions for helper executables, and install `BUNDLED-NOTICES` in the static RPM with packaging checks. |
| ANDROID-4984, preventive documentation | Historical rebranding rows still named `org.openi2pd.router` after the package move to `dev.uhden.i2pd.router`. | Mark historical rows and update the current namespace while preserving the stable installation ID and action strings. |

## Configuration evidence

| Run | Evidence on 4984bc2bf | Earlier comparison |
|---|---|---|
| [Linux](https://github.com/daviduhden/openi2pd/actions/runs/51176321475) | GCC 13, Clang 17 and reduced builds failed on test qualification/comment fixtures; install and both Java interoperability jobs passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860472205) |
| [Linux OpenSSL 4](https://github.com/daviduhden/openi2pd/actions/runs/51176332490) | GCC similarly reached the tests and also reported the `test-leaseset2-java213-regression` array-bounds error under `-Werror`; Clang failed the same fixtures. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860483251) |
| [Linux OpenSSL 3](https://github.com/daviduhden/openi2pd/actions/runs/51176326910) | Both Clang and GCC failed at the same test fixtures; GCC also reported the LeaseSet array-bounds error. No additional diagnostic appeared. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860477886) |
| [Validation](https://github.com/daviduhden/openi2pd/actions/runs/51176315220) | All three sanitizer jobs failed at the same test compilation fixtures; Perl quality passed Test::More and failed Critic on the ambiguous `record` name; source docs, fuzz smoke and agent-skills static passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860503916) |
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/51176348325) | MSYS2 failed on the new fixture qualification, `near`, and missing MinGW connectivity enum names; MSVC failed compiling `i2pd` on C4456; the compiled manual succeeded. | [92cd75e73](https://github.com/daviduhden/openi2pd/actions/runs/50918152805) |
| [OpenBSD](https://github.com/daviduhden/openi2pd/actions/runs/51176343491) | LibreSSL job completed with the same test fixture compile errors and no additional diagnostic. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860488255) |
| [Android](https://github.com/daviduhden/openi2pd/actions/runs/51176338356) | Validated by CI on 4984bc2bf: arm64/x86_64 build, JVM unit tests, Lint and API 29 UI/instrumentation passed; signing was skipped. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860498805) |
| Packaging, instrumented TSan, agent knowledge | [Packaging 51176353086](https://github.com/daviduhden/openi2pd/actions/runs/51176353086), [TSan 51176357518](https://github.com/daviduhden/openi2pd/actions/runs/51176357518) and Agent Knowledge Validation 51176310055 succeeded on 4984bc2bf. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860509179) |

The earlier BUILD-041 qualification fix compiled; it did not validate the
downstream suites. No sanitizer runtime trace, crash or OOM was produced by
the compile stops. MSVC completion, strict-warning permutations and future
Android signing coverage remain open.

## December 23, 2026 multi-distribution packaging continuation (static)

This continuation adds `docs/packaging/` (Debian/Devuan/Ubuntu, AppArmor,
Arch, Artix, Pacman, Fedora, Atomic/bootc, SELinux, Homebrew,
reproducibility, compatibility and init-system index), Arch/Artix
`PKGBUILD`/`.SRCINFO` recipes and metadata-updater support, and updates
preserved-path, container and OpenBSD packaging behavior. The following
regressions/risks were identified from read-only manual run evidence and
static review; all corrections remain **Implemented / static**, **Pending CI
compilation** and **Pending CI tests**. No local compiler, package build,
service manager, VM, AppArmor/SELinux enforcing, lintian/autopkgtest,
makepkg/pacman or workflow dispatch was performed.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| PKG-030, historical CI `51415543068` | Fedora RPM build stopped on a missing `pkgconfig(systemd)` BuildRequires; SELinux module compilation failed on `portcon` syntax; the Mock rebuild timed out with exit 137; the Fedora Atomic VM lane lacked `/dev/kvm` on the hosted runner while the Cloud VM was not independently reached after the build failures. | Align the Fedora specs' BuildRequires/scriptlets and policy source, pin bootc digests under `pinned_images`, reconcile KVM/TCG through the explicit `atomic_tcg` input, derive Cloud boot timeouts from acceleration, increase Mock timeout with container log capture and explicit no-RPMs diagnostics, preserve `%selinux_modules_install` status and avoid destructive source-tree bzip2, and require fresh Fedora 44/45/Rawhide container, Mock, SELinux compile, Cloud VM and bootc/rpm-ostree runs. Do not claim Fedora policy compliance for the prebuilt static RPM; static bundled notices/SPDX provenance remain pending. |
| PKG-031, historical CI `51415543679` | Homebrew formula validation failed with seven formula style offenses; bottles were not published. | Apply the formula style corrections statically, keep the workflow Linux x86_64/arm64 and artifact-only, validate the tap copy with `--tap-formula`, require canonical i2pd paths, and require a fresh `brew style`/audit/source-install/test/linkage run; no bottle or macOS claim. |
| PKG-032, historical CI `51415564251` / `51415562961` | Service-contracts SELinux checker hit a CMake regex error in `51415564251`; Agent Skills Perl::Critic inventory failed in `51415562961`. | Correct the source checker/inventory statically and require fresh `service-contracts`/`skills-static` runs; do not treat the historical metadata success `51415543404` as validation of these lanes. |
| PKG-035, static packaging remediation | Inventory checker expected stale `openi2pd.conf`, flat static license and `dh_installtmpfiles`; AppArmor validation expected `@include`; Debian manifest check rejected the TUI profile; Homebrew accepted noncanonical paths; packaging metadata patch omitted new files; stable v4.1.0 source lacks SELinux files; Debian/Arch helpers wrote root-owned outputs and had mode/validation gaps. | Correct checkers/fixtures and workflows, align Debian 4.1.0-2 helper behavior (`dh_installsystemd`, direct sysusers, `dpkg-statoverride`, collision-safe preinst, nonrecursive purge, `Files-Excluded`), add Ubuntu 26.04/Devuan autopkgtest/Arch-Artix git lanes, update AppArmor profiles/rules/docs and pin bootc digests. All remain Implemented / static pending fresh manual CI; never synthesize run results or a new release checksum. |
| PKG-033, static review | Common packaging needed cross-distribution docs, preserved `i2pd` identifiers, no `/etc/openi2pd` migration, AppArmor router/TUI profiles, Arch/Artix pacman recipes without mandatory systemd, dinit variant, reproducibility limits and a compatibility matrix. | Add the documentation/matrix, Arch/Artix recipes and update metadata updater; validate with `check-doc-links.pl`/`check-doc-nav.pl`, package metadata `--check`, `check-packaging.cmake`, `check-services.cmake`, `check-selinux-policy.cmake` and clean-chroot/VM package/init/service/update lanes. |
| PKG-034, static review | Docker runtime created the account/data directory without dedicated group/private mode; static Debian `package.sh` used unconditional `date -R`; OpenBSD PLIST needed root-owned read-only `subscriptions.txt` with `_i2pd` `0700` state authority; sysusers/tmpfiles basenames should match `i2pd.conf`; static packages may omit AppArmor/SELinux policy. | Apply container group/0700/root-owned-config/umask-077/`chdir` changes, `SOURCE_DATE_EPOCH`-aware changelog date (default remains wall clock when unset), OpenBSD PLIST sample ownership, `i2pd.conf` naming alignment and a pending decision for static-package security policy; test package/container import, OpenBSD `pkg_add`/rc.d and no AppArmor/SELinux parity claim. |
| PKG-027/PKG-028/PKG-029 reconciliation | `PKG-027` duplicate `update-rc.d` was traced to the static package's explicit call plus `dh_installinit` and removed, while the `i2pd-tools` split decision and AppArmor/port validation remain open. `PKG-028` static postinst quoting/phase fixes are present; Alpine image digest/repository snapshot pinning remains open. `PKG-029` tmpfiles mode re-application still conflicts with postinst upgrade mode preservation; the Debian package avoids the upgrade-time helper reset by installing tmpfiles directly, while boot-time `systemd-tmpfiles` still reapplies `0700`. Arch/Artix package hooks may reset administrator log-dir mode on reinstall/upgrade, so the Arch helper separates pre/post state checks instead of claiming unconditional preservation. | Keep the rows partially open/pending as appropriate; require Debian lifecycle/static-package tests, reproducible pinned static images, and an explicit decision/test for directory mode policy before closing. |

## December 24 package and Homebrew run follow-up

Earlier-SHA manual runs exposed packaging-specific failure causes that
were corrected statically and then re-run:

- Debian derivative containers `51496073652` passed Debian and Devuan
  rows, but Ubuntu 24.04/26.04 failed `debian/tests/smoke` because the
  official Ubuntu image's `/etc/dpkg/dpkg.cfg.d/excludes` suppresses
  `/usr/share/doc` extraction while dpkg still records ownership, and
  Ubuntu 26.10 lintian reported zstd `.deb` members as malformed.
  `contrib/ci/debian-derivative-test.sh` removes the disposable
  container's exclusion list before package installation, and
  `debian/rules` passes `-Zxz` to `dh_builddeb`. Fee commit
  `51500651879` then passed all Debian directions and Ubuntu
  24.04/26.04/26.10 rows, including smoke and reinstall checks.
- Homebrew Linux formula validation `51496086533` refused the untrusted
  local tap, `51500664853` failed `Homebrew::Service` because it does
  not delegate `opt_share`, `51503138223` passed style, audit, source
  install and `brew test` but `brew linkage --test` reported the
  undeclared indirect `zlib-ng-compat` dependency, and `51507610301`
  checked only `maxdepth 1` for `.crt` files although trust anchors live
  in `certificates/reseed` and `certificates/family`. The formula trusts
  the validation tap, passes the certificate path via
  `opt_prefix/share/i2pd/certificates`, declares `zlib-ng-compat`, and
  the workflow checks trust anchors recursively;
  `check-packaging-inventory.pl` and its fixture now require the same
  Linux Homebrew zlib provider. This earlier pending status is superseded
  by the final `79cf34a95` matrix (`51614061005` passed x86_64/arm64;
  `51612713299` arm64 transient SIGILL passed on rerun).
- Floor `system OpenSSL 3.0` jobs on `cec2197fc` (`159173035034`,
  `159173035039`) passed all runtime tests but failed
  `tools-inventory-static` under Ubuntu CMake 3.28 because a standalone
  `cmake -P` script has no `cmake_minimum_required()` policy floor and
  parsed `IN_LIST` as arguments. `tests/check-tools-inventory.cmake` now
  sets CMP0057 NEW explicitly; the clean-group worker rerun passed all
  eight cases once CTest selection was reached (`cec2197fc` Validation
  `51503115252` all sanitizer jobs succeeded).
- Linux OpenSSL 3.x `51507566625` on `60c572f71` passed its runtime
  suite and clean-group rerun but failed `perl-packaging-inventory`
  after the formula moved to `zlib-ng-compat`; the inventory checker was
  corrected in `2f03deae6`. The final native, Android, OpenBSD, Windows,
  sanitizer and packaging matrices on `79cf34a95` passed (see the table
  below); historical runs remain attributed to their own revisions.
- Manual Security run `51500687170` failed dependency-review with Bad
  Request because its base-ref input was a malformed 39-character SHA
  (`e2bb96a45ff46f0c0e64b72ffbb5e1ebcac51ca`, missing the `c` after the
  9-character prefix), not because the API rejects full 40-character
  SHAs. The actual 40-character commit is
  `e2bb96a45cff46f0c0e64b72ffbb5e1ebcac51ca`; full-revision Security
  review passed on `79cf34a95` (`51612745096`), while earlier short-SHA
  dispatches (`51503161409`, `51507630509`, `51510822258`) also
  succeeded. Validate the exact revision string before dispatch and
  do not diagnose this as a 40-character API failure.
- Fedora `51503147300` (on `cec2197fc`) exposed three packaging failures:
  Fedora 44/45/Rawhide RPM builds failed `BuildRequires` for
  `pkgconfig(systemd)` despite `systemd-devel` because Fedora 44+ ships
  `systemd.pc` in `systemd`; SELinux policy compilation rejected
  `typeattribute` from `logging_send_syslog_msg` inside `tunable_policy`;
  and the Mock rebuild spent 76 minutes compiling before hitting the same
  SELinux error. `b988e1160` adds explicit `BuildRequires:
  pkgconfig(systemd)` to both specs and helper, replaces the tunable
  syslog interface with explicit gated AF_UNIX allows, and updates
  SELinux contracts/docs. The earlier pending Fedora run was superseded
  by the `79cf34a95` Fedora `51612645099` matrix pass below (RPM/Mock/
  SELinux compile, with 211 selected = 203 passed + 8 capability skips).
- Artix `2f03deae6`/`51510793568` failed `openi2pd-dinit` and the other
  init recipes with unresolved `openi2pd` runtime dependency because the
  split base package is built in the same container run but not yet in
  the pacman database. `cdd970f92` passes `makepkg --nodeps` while
  keeping explicit build-package installation, `.SRCINFO` comparison,
  namcap and combined `pacman -U` validation; the subsequent
  `79cf34a95` Arch/Artix run `51612639313` passed all ten rows.
- Reproducibility `2f03deae6`/`51510797868` (and `2f03` AppArmor job
  `159198888848`) proved every `.deb`, `.ddeb`, `.dsc` and source
  tarball byte-identical; only `.buildinfo` differed in wall-clock
  `Build-Date` and `.changes` in the embedded buildinfo checksum.
  `reproducibility-compare.sh` now excludes those metadata files and
  compares actual binary/source package artifacts; AppArmor/reproducibility
  run `51612724948` passed on `79cf34a95`.
- `451da84c2`/`51523736281` Fedora RPM builds compiled and installed on
  44/45/Rawhide but failed `%check` in exactly three legacy DSA-SHA1
  fixtures (`test-routerinfo-java213-parsing`,
  `test-netdb-router-admission`, `test-ssu2-control-plane`, all logging
  `DSA signing failed`). Fedora's OpenSSL crypto policy sets
  `rh-allow-sha1-signatures = no`; both specs now create a temporary
  `OPENSSL_CONF` including `/etc/ssl/openssl.cnf` with
  `rh-allow-sha1-signatures = yes` scoped to `%check`. The Mock rebuild
  and final Fedora matrix passed on `79cf34a95` (`51612645099`), with the
  corrected 203 passed + 8 capability-skip count.
- Arch/Artix `2f03deae6`/`51510793568` and `8fa304004`/`51521989431`
  failed at `missing filtered documentation license` after a successful
  package build/install. Official Arch/Artix container images apply
  pacman `NoExtract` to `/usr/share/doc`, `/usr/share/man` and
  `/usr/share/info`; the helper now verifies those package-owned paths
  through pacman's file lists while checking other installed payload on
  disk, and fixes its portable ERE shell-shebang check that previously
  skipped `sh -n`. The `7f7592909` run (`51536425682`) validated six rows
  through complete build/install/reinstall/upgrade/remove/init checks
  (`artix-s6`, `artix-git-s6`, `artix-dinit`, `artix-git-dinit`,
  `artix-git-runit`, `artix-git-openrc`); the remaining four rows
  (`arch`, `arch-git`, `artix-openrc`, `artix-runit`) reached the second
  (dotted-pkgrel upgrade) full rebuild and hit the 2-hour container
  timeout with exit 124. A follow-up run `68ec17f44`/`51560936081` with a
  3.5-hour budget completed all eight Artix rows successfully, while the
  two Arch Linux systemd rows (`arch`, `arch-git`) hit exit 124 during
  the upgrade rebuild at 3.5 hours. The upgrade package now skips the
  repeated test build (`--nocheck` plus rendered `BUILD_TESTING=OFF`,
  keeping the installed payload identical) and the container/job budget is
  4.5/5 hours. Follow-up run `e6262ba96`/`51595417244` exposed three
  fixture/environment issues: init-only PKGBUILDs lack `BUILD_TESTING=ON`
  (condition the replacement on its presence), several Artix rows hit
  transient mirror download failures (bounded `pacman_install` retries),
  and Arch Boost.Asio 1.92 did not complete chained `AsyncClose`→`Close`→
  `Terminate` posts in one `poll()` (all tests now drain ready handlers in
  a bounded loop via `tests/io-context-drain.h`). Arch/Artix run
  `51612639313` passed all ten rows on `79cf34a95`.
- Fedora `7f7592909`/`51536441751`: the Mock rebuild succeeded (211
  selected tests: 203 passed + 8 capability skips, and all RPMs built),
  and Fedora 44 build/check selected the same split before the helper
  failed on rpmlint errors (`use-of-RPM_SOURCE_DIR`,
  `logrotate-log-dir-not-packaged`, technical spelling terms) and a grep
  misuse that treated the spec text as a filename. Fedora 45/Rawhide hit
  the 75-minute container timeout during concurrent LTO builds. Static
  follow-up derives the checksum directory from `%{SOURCE0}`, adds
  `contrib/rpm/i2pd.rpmlintrc` passed with `--rpmlintrc`, fixes the grep
  here-string, and raises the RPM job and container timeouts. Follow-up
  run `9d41ebab5`/`51552599404` passed the complete Fedora 44 and 45
  RPM/rpmlint/payload checks with 211 selected (203 passed + 8 capability
  skips; no clean-group rerun); rawhide rpmlint 2.10 downgraded technical
  spellings to warnings and reported the now-unused spelling filter as
  `E: unused-rpmlintrc-filter`, while Mock hit the 6000 s container
  timeout during concurrent LTO. The specs now avoid those technical
  spellings in summaries/descriptions, `i2pd.rpmlintrc` keeps only the
  runtime logrotate filter, and Mock uses the same 12600 s/300 min budget.
  The final Fedora `51612645099` run passed on `79cf34a95`.
- `8fa304004`/`51521985153` passed AppArmor and both Debian package
  reproducibility comparisons after excluding `.buildinfo`/`.changes`
  wall-clock metadata; all actual package and source artifacts matched.
- `2f03deae6` passed the complete native Linux/OpenSSL 3.x/OpenSSL 4.x
  (except packaging-inventory later fixed), OpenBSD, Windows, Android,
  Validation, Packaging (except inventory), Debian derivatives,
  Homebrew, Security, TSan, Agent Knowledge and Packaging metadata
  runs; `b988e1160` passed the remaining native/Windows/OpenBSD/
  TSan/Debian, Packaging and Agent runs, and `8fa304004` passed the
  correctness/reproducibility lanes; the final Fedora/Arch/Mock evidence
  was subsequently validated on `79cf34a95` (`51612645099`/`51612639313`).

## Final December 24 validation on 79cf34a95

The complete default manual matrix on commit `79cf34a95` passed after the
Fedora/Arch-Artix/Asio-drain corrections. Exact run evidence:

| Workflow | Run | Scope / outcome |
|---|---|---|
| Linux | `51612661346` | Reduced no-BitTorrent build, component install/consumer package, Java interoperability with OpenSSL 3.x and 4.x; optional system OpenSSL 3.0 lane not selected |
| Linux OpenSSL 3.x | `51612666995` | gcc and clang full build/tests success |
| Linux OpenSSL 4.x | `51612672699` | gcc and clang full build/tests success |
| OpenBSD | `51612678445` | OpenBSD 8.0 build and tests success |
| Windows | `51612683882` | MSVC, MSYS2 Clang64 and compiled-manual jobs success |
| Android | `51612689906` | arm64/x86_64 build and unit tests success; opt-in API 29 UI and APK signing skipped |
| Validation | `51612695801` | Source API docs, Agent/skills static contracts, ASan/UBSan, UBSan, TSan and bounded fuzz smoke success; optional Perl quality skipped |
| TSan diagnostic | `51612701332` | Instrumented OpenSSL TSan success |
| Packaging | `51612650351` | Service contracts, service-install matrix including dinit, static musl, container image and Debian packages success |
| Debian derivatives | `51612707008` | Debian stable/testing/unstable, Devuan stable/testing/unstable, Ubuntu 24.04/26.04/26.10 and Debian stable upgrade lifecycle success; opt-in Ubuntu upgrade lifecycle and piuparts skipped |
| Arch and Artix | `51612639313` | All ten stable/git Arch and Artix OpenRC/runit/s6/dinit rows success through makepkg/namcap/.SRCINFO/pacman install/reinstall/upgrade/remove and static init checks; opt-in clean-chroot skipped |
| Fedora RPM/Atomic | `51612645099` | Fedora 44, 45 and Rawhide RPM builds, 211 selected `%check` tests (203 passed + 8 capability skips; no clean-group rerun), rpmlint, Mock rebuild and SELinux policy compile success; opt-in Cloud VM and bootc/Atomic VM skipped |
| Homebrew | `51614061005` | x86_64 and arm64 style/audit/source-install/test/linkage/services-info/layout success; earlier `51612713299` arm64 run had a transient `i2pd --version` SIGILL exit 132 before functional tests and passed on rerun |
| AppArmor/reproducibility | `51612724948` | AppArmor parse/static contract success; Debian two-build package comparison success with identical actual package/source artifacts |
| Packaging metadata | `51612719187` | Packaging metadata check success |
| Security | `51612745096` | Dependency review and SPDX SBOM export success |
| Agent Knowledge | `51612656071` | Agent and skills synchronization checks success |
| CodeQL | `51612638714` | CodeQL default setup success |

Skipped opt-in lanes (Android UI/signing, Linux system OpenSSL 3.0, Perl
quality, Debian piuparts/Ubuntu upgrade, Arch clean-chroot, Fedora Cloud/
bootc VM) and unexecuted runtime checks (package service starts,
Fedora VM installation, AppArmor/SELinux enforcing, bottle publication,
non-Debian binary reproducibility) remain outside this validation. The
matrix passed without the manual `warnings_as_errors` input, so it is not a
strict-warning-free build: first-party warnings `CW-DEC24-01..05` and
external packaging/toolchain diagnostics remain recorded in
[COMPILATION-WARNINGS.md](ci/COMPILATION-WARNINGS.md). The follow-up
packaging commit `d58a7106c` failed Service contracts on the pinned status
token (`51632966667`, job `159596589372`); `baefe79ca` restored it and
Packaging `51635681118` passed.

The coordination-policy commits that follow (`75e774327`/`491cd7b95`/
`a5361a4e0`) are not purely documentation-only relative to `79cf34a95`:
they change `.agent-knowledge-validator.toml`, `.agents/skills/**` and
`tests/check-agent-skills.cmake` (new 19-skill inventory and coordination
contracts) plus AGENTS/tracking/testing prose. No manual matrix is recorded
on `a5361a4e0`; only push-triggered CodeQL default-setup run `51639288238`
completed successfully there. Do not claim `a5361a4e0` or the uncommitted
B1-B17 worktree fixes were validated by the `79cf34a95` matrix.

## Manual CI triage continuation (2026-12-24, static)

GCC-only test-source failures and warnings exposed by OpenSSL-branch runs
(`CE-094`..`CE-099`), interop harness and mixed-router failures
(`TF-994`..`TF-996`), and reduced-build fixture/timeout failures
(`TF-997`..`TF-1002`) were corrected through `0ab2d8347`. Interop jobs
`159735784358`/`159735784371` on `3968f3cd1` run `51674845295` passed after
decoded staging and Java CRT signing fixes; mixed-router and full matrix
evidence remain pending final manual CI. No local build or test ran.
