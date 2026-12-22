<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Build regressions.
-->

# Build and runtime regressions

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
