# Compilation diagnostic patterns and repository-wide review

## Green compiler output does not cover fallible timer publication

The 4e6aed8d lanes compile and run their registered suites. Preventive
RT-122/123 inspect exceptions between queue/map admission and timer/
callback allocation, a separate dimension from compile success. Keep the
new witnessed fault controls pending until executed on their own revision;
do not attribute them to earlier green sanitizer suites.


## Repeated API names need per-consumer source authority

TF-114 demonstrates that a witnessed source mutation is necessary but not
sufficient: a second process can retain the same WaitForExit substring and
mask removal of the first process's deadline. Review complete receiver,
argument and inventory cardinality per diagnostic action. Distinguish
source-checker failures from compiler or sanitizer diagnostics.


## Successful native compilation does not validate source extractors

In ad9514b5 no new native compile/link error was observed. Named callable
construction preserves ownership but invalidates a literal direct-return
extractor. Review guards, mutation fixtures and consumers when refactoring
a transaction, even when public signatures retain defaults. TF-112/113
remain fixture corrections pending CI rather than compiler fixes.


## Conditional count expressions and platform warnings

C4389 may appear in a successful compile inside a failed job. Review the
conditional expression's common type before its comparison: use unsigned
observation literals and size_t count expectations, not suppression flags
or arbitrary protocol casts. Both Streaming ownership fixtures were reviewed
for this family (CW-036); updated fixtures are Pending CI.



## Multi-index transaction fixes can introduce cross-platform shadow warnings

CW-035 appears inside a successful MSVC build step even when its enclosing
job later fails for worker startup. Trace preparation bindings and later
quota/eviction loops together after a transaction refactor; distinct role
names retain clarity and avoid hiding a live iterator. Update source guards
without removing the original behavior controls. Mirror download errors before
configuration or documentation generation are infrastructure, not compiler
or source-documentation failures.


## Runtime fixture failures after clean compilation

At 6fbe50c1 all reached native targets compile; MSVC still fails two allocation
fixtures and a worker startup. TF-111 requires inspecting the assertion's C++
contract, rather than treating an exception_ptr identity comparison as proof
of changed production propagation. Preserve exact run/job/SHA and classify
runtime assertions separately from compiler errors and sanitizer reports.


## Capability caches must identify their actual link transaction

CE-092 shows that headers/version cannot identify a link probe. Include exact
selected libraries, static/runtime selection, compiler/target/sysroots and
effective flags. Preserve field boundaries before hashing and invalidate all
capabilities together. Pure identity tests are distinct from a successful
reconfiguration/link on the supported toolchain.


## Included contracts can hide later formatting failures

TF-108 follows TF-106: an included control-security checker reaches another
wrapped Java call only after its earlier stale needle is fixed. Review the
whole include chain, preserve operands and prove negative mutations change
source. Actual compiler outcomes remain distinct from text-contract failures.


## Bundled classes are not necessarily separate dependency artifacts

CE-091 follows CE-090: resolving a buildscript classpath is preferable to a
cache search, but filtering Maven coordinates can still miss classes bundled
inside the selected plugin. Resolve the actual loaded D8/R8 class code source,
check both identify the same container, and retain that container/version.
A failed report task before D8 says nothing about the tool's classfile support.


## Resolve the same compiler tool that the application actually uses

CE-090 at b001b969 demonstrates that successful Android compilation and a
failed independent D8 probe can use different R8 artifacts. Inspect effective
Gradle user-home, buildscript dependency resolution and the selected jar
version together. A generic cache search with an SDK fallback does not prove
AGP's Java 25 support. Keep probe configuration errors distinct from native
compiler diagnostics and retain exact run/job/SHA evidence.


## Separate restored compilation from runtime and fixture outcomes

At 519c0386 all reached native builds succeed, TF-104/105 regressions pass,
and MSVC still fails before authentication. Preserve the exact run/job/SHA
when updating status: a worker initialization code is not a compiler error,
and one passing fixture cannot close a different historical runtime family.
Scan successful Android and package output independently; an overall success
can retain Lint, dependency deprecation and runner-capability diagnostics.


## Expected script inventories are consumers too

TF-104 repeats across nine native/sanitizer/platform jobs although CMake's
syntax/Critic lists already name the producer. Discovery, the expected
Test::More inventory and both CMake lists form one interface. Search all
consumers when introducing a maintenance script; a configure/build pass
cannot establish expected-inventory parity. Keep source-only seam checking
separate from executing the full portability suite in manual CI.


## Review runtime after restoring compilation

At 6d0127b7, removing CE-088 restores native/sanitizer execution. Reclassify
the remaining MSVC supervisor failure from its complete CTest output; a
successful build cannot resolve a worker initialization status. Review
successful Android lanes too: Lint warnings remain independently actionable.


## Recurring Asio cancellation despite an earlier guard

CE-088 reappeared in a file absent from the earlier fixed-file scan. Search
all native components, headers and consumers when adding a timer; cover
arbitrary error-operand names, multiline whitespace and pointer receivers.
Keep valid socket/acceptor overloads separate. A name-based checker remains
supplemental to type review and compilation, especially for aliases or unusual
field names. Compare actual dependency versions before treating an older-Boost
package success as evidence for current Boost compatibility.

## Correlated dependency failures across unrelated workflows

An apt DNS outage can fail source docs, service checks and Debian acquisition
without compiling their targets. Group the exact mirror/job acquisition
failure (TF-103), retain successful compiler siblings and distinguish failed
acquisition from a failed compile or generated-doc warning. Missing package
artifacts after cancellation are not evidence of a broken install manifest.
Do not infer that unexecuted generators or service checks are clean.

## Successful compilation does not validate parameter geometry

Follow a narrowing-warning audit into public runtime constructors, not only
fixed test buffers. A size_t accepted by a constructor can overflow a later
allocation plus header, or make a failure clear exceed any valid object.
Pin supported curve/width pairs before buffer operations. Distinguish such
preventive source findings (RT-080) from actual observed compiler warnings;
keep valid internal factory inputs and both backend branches synchronized.

## Partial override annotation and bounded API lengths

CW-031 shows that adding one override can expose unannotated siblings in
a shared header. Match the complete virtual signature and review alternate
provider/template branches; do not annotate constructors or unrelated helpers.
Group repeated translation-unit emissions by their single source cause.

CW-032 shows that fixed buffer sizes can still warn at OpenSSL int operands.
Use one bounded int-domain constant for extent and length, or a compile-time
constraint before an explicit template conversion. Dynamic lengths still need
runtime bounds. Do not change size_t-capacity APIs or rely on debug assertions.

This is the reusable search guide for compiler and linker diagnostics. It
complements the observed run records in
[`COMPILATION-ERRORS.md`](COMPILATION-ERRORS.md) and
[`COMPILATION-WARNINGS.md`](COMPILATION-WARNINGS.md). CI observations and
static hypotheses must remain explicitly distinguished.

## Required triage sequence

The 2026-11-05 review adds namespace-owned array extents (CE-076), closure
member shadowing on MSVC (CW-020), real CMake wrapper entrypoints and obsolete
cache hints (CW-021), and exact-archive manual/changelog evidence (CW-022).
Follow the [runtime regression guide](REGRESSION-PATTERNS.md) for the resulting
publication, cancellation, provider-failure and accepted-handle searches.
Sanitizer configure/build stderr is now preserved independently of CTest;
negative workflow fixtures pin capture, failure propagation and upload.
CE-077 also pins a lexical tooling boundary: unnamed parameter types are not
documentation names. Keep arity, real named operands and function-pointer
checks intact when handling abstract C++ declarators.

The 2026-11-04 continuation adds these reusable checks (CE-074/075,
CW-016/017), distinct from historical runtime findings:

- Callback migrations: inspect the entire enclosing lexical scope before
  introducing a weak handle. Reuse an existing owner when authority matches;
  similarly named handles in separate lambdas or branches are not duplicates.
- Early returns: review following indentation and braces in lambda bodies.
  Correct misleading presentation without changing the guarded operation.
- Extracted Make recipes: verify delegation and helper contents separately.
  A stale check against the original file can fail; concatenating sources can
  incorrectly pass when the helper is no longer invoked.
- CMake script mode: choose recursive symlink and quoted-operand policy
  semantics explicitly. A project's configure baseline does not cover `-P`.
- JNI definitions: omit unused ABI-mandated argument names, preserving their
  types, order and exported symbols. Check actual bodies before removing a
  name and keep Doxygen parameter descriptions consistent.
- Uninitialized random output: compiler dataflow can miss a provider failure
  through an external API. SSU2 incoming-token generation now checks RAND_bytes
  before caching and propagates a zero failure sentinel through all four
  consumers. This is a static security finding, not an observed warning.
  TunnelConfig/DHT initialization still needs complete failure-contract work;
  predictable fallback values are not acceptable substitutes for entropy.
- Early compiler failures: preserve combined stdout/stderr with pipefail and
  always-upload configure/build logs, cache and configure-probe evidence.
  Missing CTest output does not imply no warnings. Negative workflow fixtures
  now pin both capture and upload boundaries independently.

1. Capture workflow, run, job, URL, full commit SHA, toolchain, platform and
   matrix entry. Retrieve the failed job log and successful sibling logs;
   successful builds can still report warnings.
2. Identify the first significant diagnostic for each affected target.
   Collapse parser/template cascades into their initiating cause. Separate
   source diagnostics from dependency, runner, permission, timeout and
   packaging output.
3. Compare the diagnosed file at the run SHA with the current tree. Mark an
   old diagnosis obsolete when later code changed its cause; do not transfer
   remote evidence to local-only changes.
4. Search for semantic variants across source, headers, tests, generated
   inputs maintained by the project, platform branches, overloads, templates
   and macros. Inspect declarations, definitions and consumers, not just
   textual matches.
5. Correct demonstrable instances and prepare a focused positive and negative
   regression. Review target membership and platform reach before declaring
   the change complete.
6. Record the source fix as statically reviewed until a manual CI run on that
   exact revision passes. Do not claim a warning-free matrix from a partial
   job or from a job stopped before the relevant target.

## Reusable patterns from retained CI history

| Diagnostic family | Search beyond the reported line | Preventive review |
|---|---|---|
| Unterminated/nested C or C++ comment (`-Wcomment`, parser cascade) | Scan all first-party C/C++ source and headers, including tests and platform-only files; distinguish comment delimiters from quoted and raw strings. | Keep one block opener/closer; exercise a lexical checker on nested, unclosed and valid-string fixtures. |
| Enum switch warning | Find every switch over the enum and all enumerators, including tests and platform branches. | Keep switches exhaustive without a catch-all that hides future values; add a regression for new lifecycle states. |
| Signed/unsigned comparison | Follow the value's source type, arithmetic range and sentinel/wrap behavior through consumers. Search relational comparisons and integer promotions, not only warning text. | Use a type/range that represents the domain; preserve wrap semantics explicitly and test boundaries. |
| `-Wfree-nonheap-object` in a standard-library trace | Trace inlined vector/string operations back to the owning project operation and allocation shape; inspect bounds and lifetime before assuming a compiler false positive. | Prefer a construction matching final size when that is semantically exact; require the affected compiler lane to decide whether the warning is gone. |
| Deprecated crypto API | Search all equivalent API families and compile-time capability branches; compare OpenSSL and LibreSSL declarations and ownership rules. | Route through a maintained compatibility boundary; preserve verification and error checks on every provider path. |
| Missing or unresolved symbol | Compare declarations, definitions, visibility, source lists, target link interfaces and conditional compilation for every consuming target. | Validate installed consumers and static/shared variants; header compilation alone does not establish link closure. |
| Android Lint warning | Inspect lifecycle/context ownership, every localized resource variant, accessibility descriptions and resource references. | Fix semantic causes; do not suppress, remove translations or alter platform support to silence a report. |
| External linker/compiler warning | Resolve the full inlining/template origin and dependency version; identify whether project code instantiates or calls it. | Track separately from owned source warnings; pursue upstream or narrow adaptation, never global suppression. |
| Unused asynchronous completion argument | Trace each callback argument through the handler and downstream calls. Distinguish unused counts from transferred-byte values that are forwarded, and distinguish the handler's unused copy of a captured request from the capture that owns its lifetime. | Omit only unused parameter names; preserve callback types, captures, lifetime authority and forwarded values. Add a static consumer review to avoid creating an undeclared use while clearing adjacent warnings. |
| Platform callback or test helper unused on one target | Follow API-mandated callback signatures and fixture consumers through their platform guards; compare Windows and POSIX branches. | Keep required ABI types and omit unused names; place platform-only test helpers under the same condition as their consumers, without dropping the test on supported platforms. |
| Test uses an unqualified domain helper | Compare the test's `using namespace`/includes with the declaration namespace and all sibling tests; scan for constants/functions from `i2p::client`, `i2p::tunnel`, `i2p::data`. | Import the owning namespace or qualify the symbol; keep the test logic unchanged and add it to the same build matrix. |
| Directional IPC endpoint rejects the reply it must send | Trace `Send`/`Receive` direction checks against the protocol registry and every error/refusal path. | Permit only the typed refusal reply in both endpoint directions; keep requests/replies otherwise role-bound and test core-to-worker plus worker-to-core frames. |
| Direct dependency formatter instantiates an unsafe dependency branch | Search all direct `address::to_string`, endpoint streaming and `LogPrint` call sites, not only the warning's object file. | Route through the project address formatter; verify the linker warning disappears on the affected platform. |
| Removal test seeds an unowned root file | Compare the fixture path with package-owned directories and the documented persistence guarantee. | Seed realistic state in a subdirectory that dpkg does not own as an empty-dir prune target; assert before and after remove. |
| CMake developer policy warning | Record the exact CMake version and policy at the call site; check whether the policy is newer than the project's minimum and which package discovery semantics its NEW behavior selects. | Guard policy selection with `if(POLICY CMPxxxx)` and verify the config-package dependency/target closure across minimum and current CMake lanes. Do not globally disable developer warnings. |

## Warning scope and policy

Treat compiler warnings, Android Lint, linker warnings, static check failures
and infrastructure notices as separate categories. Attribute each warning to
first-party code, a dependency, a toolchain or a runner. Broad warning
suppression, warning-level reduction and casts without a semantic conversion
are not fixes. Enable warnings-as-errors only after the relevant supported
matrix is clean and third-party headers remain outside the project warning
scope.

For each root cause, record its search scope and any unreviewed platform or
configuration in the appropriate inventory. Keep historical findings even
after correction so repeated patterns can be recognized; annotate their
current disposition rather than deleting their evidence.

The normative requirement is owned by
[`AGENTS.md`](../../../AGENTS.md#permanent-autonomous-development-policy).
This document provides the diagnostic-family search procedure only.

## Patterns from the `63c42ca4` batch

| Pattern | Search | Contract |
|---|---|---|
| Member call on a C array (`.c_str()` on `char[]`) | Inventory every `char`/`uint8_t` array local/member and every `name.member(`/`name->member(` where `name` is the array; distinguish a same-named `std::string`. | The `mkdtemp` buffer is already a C string; never call a member on it. |
| Partially undocumented Doxygen function | For every documented public function, compare the declared parameter names with the `@param` set; also catch a `@param` naming a parameter the declaration lacks. | `WARN_AS_ERROR=YES` needs every parameter documented, not just the interesting ones. |
| Raw `<placeholder>` in Javadoc | Scan comments for `<...>` outside `{@code}`/`{@literal}`/HTML; inventory unregistered block tags (`@implNote`, `@implSpec`, `@apiNote`, resource ids at line start). | Javadoc parses `<tunnel>` as HTML; `{@code}` escapes it. |
| Test-time `find_program(perl)` | Every CTest registration whose script re-discovers a tool; every `message(STATUS "... skipped")` followed by success. | Pass the configure-time interpreter and fail closed; a silently skipped contract is a false pass. |
| Native path separator in a comparison | Search `abs2rel`, `abs_path`, `catdir`, `catfile`, `rel2abs`, `split m{/}`, prefix `index()` checks and `File::Find` results in first-party Perl/CMake. | Normalise to `/` (and case-fold on Windows) in one helper; compare canonical containment keys with a component boundary. |
| Two-pipe capture on Windows | Every helper that drains stdout and stderr with `IO::Select`/`select`. | Win32 `select()` accepts sockets only; merge stderr into one captured stream. |
| `UNIX` guard on a portable install rule | Every `install(FILES|DIRECTORY)` and `if(UNIX ...)` around components. | Man pages and headers belong to their component on every non-Android platform. |
| Unversioned `core.autocrlf` checkout | `.gitattributes` has a `*` rule; CRLF-sensitive checkers report file:line. | Pin `text=auto eol=lf`, list binary exceptions and the one CRLF script. |
| Reserved word missing from a renderer allow-list | Every lexical guard that decides whether caller text may enter generated command/router text. | An nft verdict such as `accept` must never be usable as a table/chain name. |
| Privilege-dependent existence check in a workflow | Every `test -f`/`-d`/`ls` against a service-owned 0700 path and the `sudo` usage around it. | Either run the check as root or test a path the runner can traverse; do not read EACCES as "missing". |
| GUI-subsystem binary under headless CTest | Every CTest that launches a `WIN32` executable. | Bound the wait, print captured output and keep the exit status authoritative; a modal dialog must be a diagnostic, not a 30 s timeout. |

## Patterns from the `dc5540ae` / `c1125a75` batch

| Pattern | Search | Contract |
|---|---|---|
| Span member on a container | Every `.subspan(`/`.first(`/`.last(` call: is the receiver a `std::span` or a `std::vector`/`std::string`? | Wrap the container in `std::span` before a span operation; a vector has no `subspan`. |
| Platform-only local or parameter | Every `#if` in a test/source: is a local or parameter used only in one branch? | Move the declaration into the branch or mark the parameter `[[maybe_unused]]`; never add a warning suppression. |
| `@param` in both declaration and definition | Every member with a documentation block in a header and another block on its `.cpp` definition. | Parameters belong on the declaration only; Doxygen merges both and reports duplicate sections. |
| RouterInfo option list encoding | Every `WriteString (key)` followed by a raw delimiter and another `WriteString`. | One length-prefixed value per option; commas stay inside the value (`pq=4,3`). |
| Declared length vs backing capacity | Every guard that compares `len` to a protocol size before reading a fixed cell. | Capacity (`maxLen - offset`) is the memory-safety bound; a declared length may reserve a header and must get its own floor. |
| Parser mutating live state before validation | Every tracker/metainfo/peer parser: is the destination container cleared/filled before the enclosing document validates? | Parse into scratch storage and commit only after full validation; a malformed document keeps the last good state. |
| GUI-subsystem informational flags | Every Windows entry point that answers `--help`/`--version`; CRT `__argc/__argv`, console code page, MessageBox, `exit()` teardown. | Answer before any console/GUI/daemon state, take `GetCommandLineW()` as authority, write the inherited handle (or borrow the parent console), and `_Exit`. |
| `PROC_THREAD_ATTRIBUTE_*` value lifetime | Every `UpdateProcThreadAttribute` call. | The value storage must live until `CreateProcess` returns; block locals are a dangling pointer. |
| Userenv profile SID ownership | Every `CreateAppContainerProfile`/`DeriveAppContainerSidFromAppContainerName` result. | Release with `FreeSid`; only `LocalAlloc` capability SIDs use `LocalFree`. |
| Nested Job Object | Every `CreateJobObject`/`JOB_LIST`/`AssignProcessToJobObject` path. | A nested job cannot set UI limits; containment and resource limits are mandatory, UI restrictions are optional and must be reported when dropped. |
| `argv[0]` in a CLI test needle | Every CMake tool test that greps for a usage line. | Assert `usage: ` plus a synopsis token, never the executable path. |
| Base64 padding across reads | Every streaming base64 decoder and its `=` latch. | Decode per quartet so padding terminates the stream; report `data after padding` distinctly, including across a read boundary. |
| Dotted version comparison | Every SAM/version parser and test. | Follow Java `VersionComparator`: the depth is not fixed, any in-range dotted bound is legal, only non-digit components are malformed; a response vector is bound to the nonce count. |

## Additional Doxygen patterns from the `41320539612` continuation

| Pattern | Search | Contract |
|---|---|---|
| Javadoc inline tag in a C/C++ comment | Search `{@code`, `{@link`, `{@literal`, `{@inheritDoc}` in every Doxyfile input; Doxygen may read `@code` as an opening block with no `@endcode`. | Use backticks in C/C++ comments; Javadoc inline tags are Java-only. |
| Unbalanced command block | Count `@code`/`@endcode` and `@verbatim`/`@endverbatim` per documentation block. | Every opening command needs its closing command; an unbalanced block aborts at the end of the comment. |
| Documented name not in the declaration | For every `@param` name, check the following declaration's parameter list; array parameters (`char * argv[]`) must yield `argv`, not be dropped. | Doxygen reports "argument ... is not found in the argument list"; document only names that exist. |

## Patterns from the `4e776a39` batch

| Pattern | Search | Contract |
|---|---|---|
| `char` container passed as a byte span | Every `std::span<const uint8_t>`/`std::span<uint8_t>` parameter and caller; `std::string`, `std::string_view`, `std::array<char,N>`, literals. | `std::span` only converts from the same element type: use a borrowing `reinterpret_cast` helper with full-expression lifetime, never an implicit conversion. |
| Win32 device name as a fixture | Every test fixture basename whose stem is `NUL`, `CON`, `AUX`, `PRN`, `COM1-9` or `LPT1-9`, with any extension. | Such a path is the device in every directory, so the tool reads EOF and writes nothing; use a compound stem and pin the fixture bytes. |
| Reused `CreateProcess` mutable buffer | Every `CreateProcessW`/`CreateProcessAsUserW` retry path. | The API may modify the command-line buffer; build one buffer per attempt. |
| Containment disabled by policy | Every spawn path that conditions Job Object creation/assignment on a flag or handle validity. | A worker must never run outside its Job Object; refuse the policy or fail closed on an invalid handle. |
| Test worker bypassing the production entry | Every supervisor/IPC test that implements its own worker loop. | The worker must go through `RunWindowsWorker` (handshake, nonce, role bind) or the test can silently skip the required protocol. |
| GUI-subsystem informational flags | Windows entry points, CRT `__argc/__argv`, console attach, `exit()` teardown. | Answer from the raw command line before any argv/console state; never fall back to an empty CRT vector and start a router. |

## Preventive patterns from the 2026-11-01 subsystem audit

These were found by static review, not by a compiler. Each is a pattern to
grep for before the next dispatch.

| Pattern | Why it matters | Search |
|---|---|---|
| Deferred handler holds raw `this` on an io_context that survives `Stop()` | `io_context::restart()` replays the queue, and destruction can precede it. Ownership must be a weak/shared token plus a generation/stopped check. | `boost::asio::post`, `async_wait`, `steady_timer` in `Transports`, `I2PControl`, streaming/session code |
| Buffer resized inside a receive loop | A tolerated refusal that continues the loop shrinks the next `recvmsg()` capacity and turns a later valid record into a fatal truncation. Keep one fixed-capacity storage and decode a view. | every `ReceiveWithFd`/loop-local `std::string`/vector used as a `msghdr`/`iovec` target |
| Refusal that names an unknown enum | A typed `Error` whose offending-type field has no registry row cannot be decoded by the peer. Attributability requires type validity, not just magic/version/length. | `RejectFrame`, `EncodeError`, both POSIX and Windows channels |
| Frame type chosen independently of the capability | A `RequiredFile` type sent without a descriptor is refused before parsing. Derive the type from whether a descriptor is attached. | `ConfigureLogFd`/`ConfigureLog`, any `RequiredFile`/`RequiredSocket` message |
| `std::string`/`string_view`/`char[]` passed to `std::span<uint8_t>` | No element-type conversion exists; the error blocks every platform. Use one borrowing helper with full-expression lifetime. | every byte-span parameter |
| Interpolated format string | `sprintf("%.${n}f", …)` becomes a conversion bug when the value changes; use `%.*f`. | all Perl/shell format calls that embed a variable in the template |
| Byte length used as a column budget | UTF-8 text must be measured with `terminal::text::Width`/`DisplayWidth`; a byte budget truncates Cyrillic/CJK labels and tears the layout. | every `Put(text, limit)` caller and every width computation |
| Duplicate platform table | Two copies of a width table or address classifier drift. Keep one owner and include it from both branches. | `tui/main.cpp` vs `TerminalWin32.cpp`; `HTTPProxy` vs `SOCKS` |
| `GetFileType`/`GetLastError` sequence | `GetFileType` does not reset the last error on success; set `SetLastError(NO_ERROR)` before the probe or a stale code rejects a valid handle. | every Win32 handle probe |
| Missing direct include for a new standard type | Transitive Asio/Boost includes can disappear; each changed TU must name the headers it uses (`<chrono>`, `<cctype>`, `<span>`, `<thread>`, `<functional>`, `<sys/time.h>`). `daemon/UPnP.cpp` relied on `Log.h` for `std::bind`, and `tui/TuiClient.cpp` on a transitive `struct timeval`. | new helper in a large TU |
| MSVC C4996 from test-only CRT calls | A source linked by many test executables can repeat one warning across the matrix; inspect the shared translation unit once, then search sibling test helpers for the same deprecated CRT use. | Use the supported secure CRT API with explicit ownership on Windows and retain the portable API on POSIX; do not globally disable C4996. |
| Hardening option accepted without equivalent platform flags | Compare workflow options against every compiler branch; do not silently omit hardening on a supported platform or apply ELF flags to PE images. | Keep compiler and linker mitigations paired, architecture guards explicit, and a compile-free contract for the intended option set. |
| `defined(DOXYGEN)` without a Doxyfile `PREDEFINED` | The declaration is stripped from the generated API docs. Add the predicate or drop the branch. | `docs/Doxyfile.source` against `DOXYGEN`/`_WIN32` guards |

## Warnings that would appear under a stricter lane

- `Torrents.cpp::ParseTrackerResponse`'s lambda parameter `buf` shadows the
  function parameter (only `-Wshadow`).
- `daemon/TuiServer.cpp` compared `EAGAIN` and `EWOULDBLOCK`, the same
  constant on Linux (only `-Wlogical-op`); the duplicate spelling is removed
  from both sites.
- No `-Werror` exists in the tree today; these are recorded rather than
  suppressed, and a stricter lane must fix or justify them first.

| Record signature length is the identity's, not the signer's | An offline/transient signer of a different type writes past a buffer sized by the identity. Refuse an offline signer (or a length mismatch) for RouterInfo/LS1 instead of publishing an unverifiable record. | `GetSignatureLen()`/`Sign()` pairs; `LocalRouterInfo::CreateBuffer`, `CreateNewLeaseSet`, `LocalLeaseSet` |
| Mutable store type selects a wire layout | A decrypted record overwrites `m_StoreType`, so a layout decision based on it reads ciphertext. Keep an immutable outer-layer marker and never read `GetBuffer()`/`GetStoreType()` without `IsValid()`. | `LeaseSet2::Update`, `ExtractPublishedTimestamp`, `ReadFromBufferEncrypted` |
| Raw client line in a diagnostic | A tab-separated/mistyped control command can carry `DESTINATION=<private keys>` or `PASSWORD=`. Log only length/field count, never the line. | every `LogPrint` that receives a request buffer |
| Shared `shared_ptr` member reset across threads | `if (m_X)` is not synchronization. Guard with a leaf mutex and take a shared copy per use. | `I2CPDestination::m_Owner`, `I2PServerTunnel::m_Resolver`, service members touched from admin threads |
| Fail-open configuration upgrade | An old-format whitelist whose entries all fail to parse must deny, not open. | `accesslist` migration, `filterDefinition`, `targetForPort` |

## Patterns from the `4f76f65f` batch

| Pattern | Why it matters | Search |
|---|---|---|
| `.data()` on a const view passed as a writable out-parameter | `Tag`/`IdentHash` expose only a const `data()`, while the OpenSSL `SHA*` functions write through their third argument. The implicit `Tag` conversion is non-const; selecting `.data()` is ill-formed. Use a mutable array or the object conversion. | every `SHA256`/`SHA1`/`SHA512` call whose output is a `Tag`, `IdentHash` or `.data()` |
| CMake script relies on a policy default | `cmake -P` has no `cmake_minimum_required()`, so CMP0012 OLD makes `while(TRUE)` false and re-reads a TRUE-valued variable as an undefined name, silently skipping or inverting a check. Use `while(1)`/`if(1)` and set `cmake_policy(SET CMP0012 NEW)` in any script that branches on a boolean variable. | `tests/*.cmake`, `tools/*.cmake` invoked with `-P` |
| Tool installed by one composite action used in the next | A shell-local `brew shellenv`, virtualenv or exported PATH does not survive into another composite step. Resolve the binary by absolute path or re-establish the environment, and do not suppress the lookup error. | every `brew`, `python`, `perl` or tool invocation in a follow-up action |
| Platform guard removes the only use of a parameter | Android/Windows branches can turn a shared signature into an unused parameter warning. Mark it `[[maybe_unused]]` with the platform reason instead of deleting the parameter. | `#if !defined(ANDROID)`, `#ifdef _WIN32`, `WITH_BINARY=OFF` paths |

| Guard added after an early `return` | The new branch is unreachable and its regression fails. Place the check before every early exit and keep a positive control that proves the guard is reached. | every new `if` in a classifier/parser with preceding `return false`/`return` |
| Optional snapshot dereferenced in a test | `status.Get(...)->field` is UB when the publisher did not create the entry and stays green in a `/UNDEBUG` build. Use a checked accessor. | every `->` on `std::optional`/`i2p::expected` in tests |
| All-slash path accepted as a policy root | `unveil("/", "rwc")` grants the whole filesystem. Reject `//`, `///` and `/` in both the builder and the applier. | unveil/root construction and hand-assembled policy objects |

## Published revision `56f17c0f` (2026-11-02)

| Pattern | Why it matters | Search |
|---|---|---|
| Parser returns `string_view` into caller-owned input | A temporary concatenation can die at the end of the call while a parsed result still exposes views. Keep the input in a named owner for the full result lifetime; distinguish this test-fixture defect from production consumers that parse and consume synchronously. | parser APIs and results containing `string_view`, especially blocklist, DHT, IPC and config tests |
| Convert untrusted integers to enums before validating the domain | Loading an arbitrary integer directly into an enum can trigger UBSan and lets invalid values reach switch logic. Validate as an integer and return an optional/expected enum only for supported values. | integer config parsing, wire/parser conversions, `static_cast<enum>` and enum lookup APIs |
| Reopen a security-sensitive path after a separate chmod/create step | Path replacement between validation and open can redirect secret output. Use the single validated atomic no-follow writer and inspect all fallbacks, not only the normal path. | private key/router state creation and every `CreatePrivateFile`/ofstream fallback |
| Index a normalized identity before checking it is non-empty | Public storage helpers can receive an empty value through a future caller even when current identity producers are canonical. Return a defined failure value before indexing and pin the empty-input contract. | `HashedStorage::Path` and all shard/path helpers indexing caller-provided strings |
| Dependency policy differs between build and installed consumers | A clean configure does not guarantee a clean `find_package()` consumer. Set policies only when available in the project and repeat dependency-discovery policy in the exported config include; preserve the consumer's surrounding scope. | every generated/exported `*Config.cmake` that calls `find_dependency()` |

### Timer cancellation and minimum-version assumptions

CE-008's deprecated timer error-code overload reappeared in local RPC/SOCKS
changes. Boost 1.74 documents it as deprecated, while current Asio exposes
parameterless cancel only. The API present at the minimum version is not
necessarily portable across the complete supported range. Use cancel() for
timers, retaining socket error-code overloads. The expanded source contract
covers I2CP, SAM, SOCKS and RPC. These static corrections await compilation;
no old remote run validates them.

## 2026-11-07 preventive review

- CE-078: require direct headers at every filesystem namespace consumer;
  transitive includes vary with platform and test support translation units.
- CE-079 / CW-022: compare an assertion with the exact-run uploaded payload
  before changing install authority. Canonical package and static-bundle names
  can intentionally differ.
- CE-080: a source guard must recognize secure RAII ownership, not insist on
  the removed raw cleanup spelling. Pin deleter and owner together.
- CW-023/024: review platform macro definitions and value-copy range loops
  across siblings, including successful compiler output.
- Floating dependency names do not pin coverage: the OpenSSL 4 configure
  artifact now identifies 4.1.0, leaving explicit 4.0.x coverage pending.
- Host Git availability does not imply VM or CTest PATH availability. Declare
  the fixture dependency and preserve its interpreter-specific environment.

## Post-publication source/tooling review

- A lexical portability guard needs complete keyword boundaries. Matching
  `open` as a prefix inside `openbsd` consumed a later quoted pipe literal;
  add a safe control beside real unsafe operands rather than deleting guards.
- Treat source-build success separately from CTest failure and sanitizer
  reports. Removing CE-078 exposed runtime families, not a clean matrix.
- A debugger quit command can have different syntax from a shell exit code.
  Inspect official command grammar and classify exception markers even when
  the debugger process itself returns zero.
- ThreadSanitizer requires dependency synchronization visibility. Retain
  reports from uninstrumented providers and prepare an instrumented-library
  lane; warmup, serialization and suppression do not establish correctness.

- A source-contract operand name is meaningful only in its owning API.
  `address` is a raw reseed URL in one component and a parsed hostname in
  another. Scope negative guards to the owning source/member; keep multiline
  matching without banning unrelated functional diagnostics (CE-081).

## 2026-11-08 — Configure and typed-source contracts

- Target sanitizer flags are too late for executable configure probes linking
  instrumented dependencies. Preserve the API probe and propagate the runtime
  through configure-time linker flags; retain the exact failed link command.
- A compiler predefined feature macro must keep its existing value. Backport
  the narrow upstream guard in an isolated pinned source tree, not a global
  installation or warning suppression; retain source and patch hashes.
- Named source concepts keep callback contracts reusable and documentation
  extraction unambiguous. A checker limitation is not a compiler diagnosis.
- Protocol enum growth invalidates hard-coded unknown-value fixtures. Derive
  boundary values from the registry and separately test framing/authorization.
- New provider-failure exceptions require reviewing constructor and send-state
  consumers, direct includes, partial caches and nested message construction.
  A normal-looking zero return must not disguise failure as omitted padding.

## 2026-11-08 — Shared assertion and CLI failure seams

- A repeated successful-job command warning can originate in one shared test
  configuration. Inspect normal tests, tool tests and fuzzers together;
  source-level assertion initialization must precede cassert and any PCH.
- Removing a fallback can correctly introduce an exception in a library while
  exposing a missing executable boundary. Preserve fail-closed generation;
  adapt CLI status/stdout/file contracts rather than restoring weak output.
- Strict known-field parsing invalidates fixtures that treated wrong types as
  absent fields. Preserve out-of-range typed-value controls alongside invalid
  type controls, and review all consumers of the shared parser.

## 2026-11-08 — Fixture schema, signedness and analyzer families

- Compare signed result APIs and unsigned size expressions with signedness-
  aware operations such as std::cmp_equal; narrowing casts can disguise a
  negative result. Inspect the declarations of analogous count APIs first.
- A transport fixture must satisfy the real message registry before testing
  later lifecycle behavior. Empty payload does not mean an empty record.
- A digest's semantic identity determines its width: a torrent info hash and
  an I2P destination hash are not interchangeable byte containers.
- Localize Perl's input record separator with explicit undef for slurping;
  preserve dynamic restoration and don't change helper return values while
  repairing argument-unpacking or final-return diagnostics.
- Group Perl::Critic by policy and owning parser. A blanket /x conversion can
  change meaningful whitespace and hash characters; preserve the analyzer
  gate and track remaining debt instead of suppressing it.

## 2026-11-08 — Library facilities and fixed-width interfaces

- A C++23 translation unit can still use a libc++ missing a C++20 library
  specialization. Reuse capability-selected ownership wrappers and test the
  explicit fallback type without changing feature macros across TUs.
- A typed fixed-width hash is not a standard container. Inspect its actual
  public extent API before adapting a fixture; audit related byte/bit helpers
  for signed offsets and caller-supplied lengths before raw encoder access.
- vcpkg architecture names, Android ABIs and emulator names are different
  namespaces. Keep prefixes/cache inputs coherent, and set overlay floors
  after the pinned upstream include rather than relying on an overwritten
  outer cache hint.
- Inspect the exact generated package data/control archives. Content growth
  can cross compression thresholds without changing the install manifest;
  plain-or-gzip document checks must still reject a missing pair.

## 2026-11-08 — A compiled matrix can fail an inventory contract

Treat the 6390fdea portability assertions as test-infrastructure failures,
not compiler or linker diagnostics. A new helper can be registered correctly
in both CMake consumers but omitted from the independent discovery universe.
Search all inventory layers, preserve equality in both directions, and cover
new source classes such as top-level tests/*.t. Inspect successful sibling
target output before changing warning policy: there is no justification for
suppressing native diagnostics to repair a Perl manifest mismatch.

Historical workflow identity uses workflow_id, not display name. The current
332-run inventory has fifteen IDs but eighteen names after renaming. Keep
exact source revisions, job IDs and optional-lane skips in any clean-build
claim; an arm64 Android success does not validate the x64 device dependency
triplet or the Java 25 UI suite.

## Timer APIs and clock-specific template branches (CE-088/089)

Timer cancellation overload availability is independent of socket APIs.
Retire callback authority before invoking throwing cancellation and contain
only the documented system error at nonthrowing teardown boundaries. Search
fixtures as well as production code.

A relative timed-mutex wait can instantiate the same steady-clock backend as
an absolute wait. Inspect the standard-library branch before substituting
call spellings; wall-clock conversion weakens monotonic transaction bounds.
The supervisor now uses a condition-variable admission gate with a short
state lock and predicate waits. Its prepared concurrency regression must run
on the exact failing TSan toolchain before closing CE-089.

## Cross-unit comparisons after upstream tuning

Changing the torrent rate period from 20 to 2500 milliseconds exposed a
regression assertion comparing numeric 30 seconds with milliseconds. Compare
chrono durations, not raw constants with different units. Review adjacent
sampling and idle-decay comments and consumers whenever upstream changes a
period; direct rate samples and idle decay remain separate mechanisms.

## Host interpreter and wrapper closure

Finding Perl is insufficient if a separately found prove wrapper invokes a
different runtime. Explicitly select the host toolchain interpreter and use
it for every TAP file. Distinguish native Win32 ACP paths from MSYS UTF-8
paths and from Git's UTF-8 output; repeated decoding does not fix a wrong
filesystem/process boundary. Keep complete Unicode fixtures and exact
interpreter/cache evidence.

## Schema-aware source checkers and comment recognition

A YAML package list is data; a run scalar is executable source. Keep masking
restricted to known action input schemas and direct indentation, preserve
line numbers, and prepare nested-map and inline-interpreter negative controls.
Do not fix a checker false positive by disguising the package or suppressing
its diagnostic. Javadoc-like prose inside ordinary comments is a separate
observed Lint problem: opener-only correction preserves executable behavior,
while a demotion guard prevents silent coverage loss.
## Fixture grammar versus compiler failure

At 176aec32, nine native lanes compile then fail the same TAP containment
case. Reference-style Markdown is outside the checker grammar, so its
negative fixture never exercises resolution. Confirm parser admission with
an existing-target control before changing security code. Record this under
TF-100 rather than inventing nine compiler failures.

## Repository root versus CMake project entry

TF-101 at 02901127 demonstrates why direct script success does not validate
registered argv. PROJECT_SOURCE_DIR is build/ in this layout; PROJECT_ROOT
names the repository. Inspect every command consumer and source path, then
pin the registration itself in the build-system source contract. Global
search found only one wrong PROJECT_SOURCE_DIR operand in test registration.
The script also rejects an invalid root before attempting source reads.


### Supported-floor checks include source contracts

A compile-free checker still has interpreter command requirements. Use
function scope for included fixtures at the project CMake 3.24 floor;
`block()` needs 3.25. Preset schema requirements are a separate boundary.
Review shared builder size arithmetic before addition, not merely the final
cast to a wire field; outbound I2CP now shares this admission pattern too.


## Recurring timer API guards must precede native builds

CE-088 recurred in disposable proxy deadline/retry owners. Distinguish
reusable timer cancellation from destruction of a disposable wrapper and
from socket/acceptor overloads. Name-only guards missed retry; concrete
same-stem header/source declarations extend coverage without claiming AST
resolution. Crucially, a source checker behind CTest cannot report before a
shared compile blocker. The prepared independent skills-static lane runs
both the existing timer checker and mutation contract without a native build.
Mutations must establish actual input change and the expected diagnostic;
keep valid socket controls and unrelated identifier scopes.


## Successful script-mode checks still require warning review

CW-034 came from the project's own helper, despite both jobs succeeding.
Review callers' policy context and data geometry: empty list operands can
trigger policy diagnostics absent from the native configure path. Construct
only meaningful configuration names, retain the declared CMake floor, and
prepare a policy-free child with developer warnings treated as errors rather
than globally suppressing diagnostics or changing unrelated caller policies.

## c9e81108 diagnostic classification

Identical assertions across compilers and sanitizer configurations can
indicate a shared fixture contract violation. Check the fixture inputs
against production sentinels before changing a timer or sanitizer policy.

## Android deprecation attribution

Inspect detailed Gradle warnings in successful unit/Lint, documentation,
APK, R8-probe and device steps before changing a plugin or language target.
Use a per-invocation warning mode so the log contains the originating
diagnostic. The aggregate Gradle 10 notice alone leaves attribution open.
See [CW-A5-01](COMPILATION-WARNINGS.md#a5ebd51d-successful-job-diagnostics).

## Documentation dependency evidence

For auxiliary documentation jobs, classify package installation, generator
execution and secondary scans independently. Gate consumers on the tool
install outcome while allowing scans after a successful setup and a failed
generator. Compare runner package indexes across siblings before
attributing a missing package to an image-wide regression.

### Gradle DSL property migration

Translate reported synthetic property setters to explicit assignment.
Search sibling Gradle sources for equivalent settings and update exact
source guards with the DSL. Keep real AGP method calls intact. Attribute
dependency deprecations from a call stack before editing dependencies.

### Check a device as the consuming user

When a build prepares a device-backed integration test, verify both the
device node permissions and the tool's ability to use it under the same
runner identity. A visible node alone does not establish device access.

### Distribution tuple construction and script-mode list operators

For a diagnostic originating in tuple constraints, trace the insert
operation and mapped type as well as the compiler and standard library
pair. A named domain record avoids incidental nested tuple constraints
while keeping the pending-query fields explicit. Separately, check
script-mode CMake operators under the oldest exercised toolchain.

## Perl match results across guards

When a parser or build-inventory check needs a capture after a guard,
store the match result in a lexical variable and check it for definedness.
This ties the consumed value to the current input and preserves empty or
zero captures where the grammar accepts them. The 48680786 review applied
this to TOML tokens, Markdown fragments, navigation entries, workflow
triggers and CMake list extraction. See
[TF-486-01](TEST-FAILURES.md#48680786-manual-batch).

## Configuration contract changes require fixture inventory

Review each synthetic producer of a configuration alongside the real
file and its checker. Search by configuration key and former value.
Gradle's Android resource qualifier `zh-rCN` differs from the locale
metadata tag `zh-CN`. Preserve both spellings at their own boundaries.
[TF-029-01](TEST-FAILURES.md#029ffd46-manual-batch)

## Preserve semantics during Perl policy cleanup

Keep significant whitespace explicit when adding regex extended mode.
Check byte-normalization positives and refusal cases separately. Before
opening an output stream, build the complete record when feasible and
check failures both when writing it and when closing the stream. Keep
multi-stage validation complete before the vector producer replaces any
template.
[TF-652-01](TEST-FAILURES.md#652024d2-manual-batch)

## Keep lint cleanup tied to fixture behavior

Use exact literal matching for repeated prose mutations. Assert the edit
before running the checker, including mutations expected to be accepted.
Capture a subprocess wait status immediately after closing the pipe.
A shift alone can discard the signal bits that make a run fail.
[TF-AA78-01](TEST-FAILURES.md#aa78fa46-manual-batch)

## Treat build variant diagnostics as variant-specific

When Android release lint reports a missing ABI, compare the packaged ABI
filters with any emulator-only overrides. An x86_64 device job does not
alter the ABI contents of the arm64 release artifact. Keep native compiler
warnings, release compatibility lint and dependency deprecations separate.

## Keep source contracts compatible with lint formatting

When a source guard checks a fixture diagnostic as text, keep the
diagnostic in a literal operand and quote it when interpolating into a
regex. Trace all markers consuming the same source file. A formatting
rewrite can otherwise break multiple platform lanes after a clean build.

For a strict manual generation failure, inspect the canonical page named
by each diagnostic. A successful render of an earlier page leaves later
pages and the help compiler unverified. See CW-49AE-01.

## CP-FFC9-01 — Strict options across independent build trees

The [OpenBSD job](https://github.com/daviduhden/openi2pd/actions/runs/45706593729/job/139530052308)
passed the strict input to build-output. Its POSIX Make phase configured
build-make separately and omitted I2PD_WARNINGS_AS_ERRORS. The workflow
now forwards that input to both configurations and retains build-make.log
on either exit. A mutation removes only the Make argument to verify the
guard. Windows MSVC, MSYS2 and the Linux OpenSSL composite each pass
the input at their respective configure boundary. Pending CI tests.

## Socket shutdown visibility

For an accepted socket and a pending handshake, compare the caller's
class with the class declaring the close helper. A call through another
instance inside the socket class can be valid while the same call in
its listener cannot compile. Check both late admission and Stop.

## BUILD-039

Inspect virtual access at the call site's static type. Verify both
ownership and pointee constness when a snapshot API is shared between
observer and mutation paths. Compile each handler in the manual matrix
even when earlier targets stop before that translation unit.

## BUILD-040

An explicitly typed loop variable cannot repair mixed braced range
deduction. In Java, select a single operand type before choosing a UI
overload. Inspect feature-disabled builds for helpers whose callers
are conditional. For ownership warnings compare construction and
assignment paths in both expected implementations.

A local using directive in a helper cannot resolve free functions in
main. Review pointer and span overloads at each call site. A passing
fuzzer can use the fully qualified name while a separate unit test
fails to compile. See [BUILD-041](../build-regressions/BUILD-REGRESSIONS.md).

## Namespace and literal hazards in newly reached fixtures

A local `using namespace` inside one function never reaches `main` or
another anonymous helper; qualify project namespace symbols at each
call site. C++ hex escapes consume following hexadecimal digits, so
adjacent identifier text must be a separate string literal. GCC
`-Warray-bounds` can reject `.back()` on a vector whose nonemptiness
is not proven; assert the invariant before indexing instead of
changing the fixture's intent. Windows headers define legacy macros
such as `near`/`far`, so never use those spellings for locals in code
compiled on both platforms, and MinGW headers may omit newer enum
members such as `NLM_CONNECTIVITY_*_LOCAL`; exercise the same
contract with universally present bits.

Per-function MSVC C4456 shadowing is compile-fatal under `/WX`. Rename
inner parser locals rather than suppressing the diagnostic. Check
`git grep` for sibling declarations in the same function when adding
nested parser branches.

## Successful jobs still require warning and skip review

A green default matrix is not a warning-free build. The 79cf34a95
matrix passed without the manual `warnings_as_errors` input while
emitting `Timestamp.cpp:46` unused-function, `SAM.cpp:234/1855` unused
`ignored`, `I2CP.cpp:3116` enum/uint8 conditional and
`test-rsa-identity.cpp:89/158` GCC 15/16 array-bounds warnings. Inspect
successful job logs, not only failed jobs; include sanitizer,
distribution, packaging and Windows/OpenBSD/Android siblings. Treat
the external Lintian/rpmlint/namcap, Landlock ABI, Gradle/AGP and
expected CMake negative-probe lines as separate from project compiler
warnings, and never hide warnings with a suppression flag.

## GCC 15/16 vector range-insert array-bounds

When GCC 15/16 inlines `std::vector` range insertion into libstdc++
`stl_uninitialized.h`, it can report an out-of-bounds memcpy for a
vector built from a prefix plus digest. Build the destination at its
exact final size and copy each validated source region with bounded
`memcpy` (checking nonempty inputs first), rather than relying on
range-insert template deduction. This fixes `test-rsa-identity.cpp`
without changing the RSA fixture intent; pair it with strict-warning
and sanitizer lanes.

## No-argument timer cancel leaves error_code locals unused

After a timer/resolver migration to no-argument `cancel()`, a remaining
`boost::system::error_code ignored` local is dead and warns under
Clang/GCC. Remove the local at every caller; do not cast it away. This
is the `SAM.cpp:234/1855` pattern and applies to similar Asio cleanup
blocks.

## Enum/byte conditionals and pinned source contracts

Make enum-to-byte/uint8 conversions explicit in conditional
expressions (`I2CP.cpp:3116`) rather than relying on `-Wextra`-silent
implicit conversions. Separately, documentation status tokens such as
`Implemented / static` are source contracts read by checker scripts:
moving or rewording them in packaging/init-system pages breaks
`check-services.cmake` even when the code is unchanged. Update the
documentation and its checker fixtures together.

## Test seams and template instantiations

When a private member is the only observable test seam, expose it
through the existing typed test-access struct (or explicit template
instantiation definition in the owning translation unit, as with
`ClientContext::ReadI2CPOptions`) instead of friending or widening the
public API. For a `weak_ptr` callback that needs a derived method,
cast the locked pointer to the concrete type and null-check it
(`std::static_pointer_cast<I2PTunnelConnectionIRC>(weak.lock())`).
Unqualified project constants in tests need full namespace
qualification (`i2p::I2NP_MAX_MESSAGE_SIZE`).

## Capability skips, clean-group reruns and CodeQL language drift

Count CTest outcomes as selected = passed + failed + skipped. A Fedora
`%check` result of 211 selected tests is 203 passed plus 8 capability
skips, not 211 passed; do not claim a clean-group rerun unless the
workflow actually executes one and rejects skipped results. CodeQL
default setup can advertise a language with no source files; treat a
JavaScript/TypeScript finalization configuration error as language
drift, not a compile failure, and keep CodeQL-only push results
separate from the manual validation matrix.
