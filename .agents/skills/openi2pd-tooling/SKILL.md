---
name: openi2pd-tooling
description: Use when changing openi2pd native tools, the firewall rule generator, Perl maintenance scripts, i2pdctl, or tool install/inventory/provenance tests.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd tools and Perl

The branding inventory covers the desktop entry, installer and shell
identifiers. Preserve localized shortcuts and resource references in
`tools/tests/validate-branding.t`. When adding worker reports, keep
the public summary restricted to the expected names and explicit
verdicts. Include shared CI entry points in `perl-portability.t`.

Keep the SAM probe and reporter tables independent. Negative fixtures must
reject missing evidence and preserve observed mismatches. Register nested
scripts in both CMake inventories and perl-portability.t discovery.

The tracking tables are inputs to `test_workstreams.t`. Keep their column
labels, ID separators and the independent phase and evidence vocabularies
in sync. Reconcile this fixture in both manual workflows, their checker,
negative cases, CTest and the Perl syntax and style inventories.

Keep the literal no-checkout supervisor contract, the per-entry opt-ins
and their negative cases in `check-workflows.pl` and
`maintenance-checkers.t` aligned. Reject prose or folded continuations
between the job guard and the next key. Check runner timeouts inside the
called workflow. GitHub does not allow them on a reusable call job.
When editing the checker, reject an attempt output sourced directly from
the run context. It must come from the last successful step of revision
review. Mutate the CHM digest, artifact ID, attempt and each Windows
checkout separately, including the MSVC default build for older sources.
Keep synthetic appearance arrays well formed when mutating Android
theme keys. Check persistent tokens and translated labels independently.

## Activate when

Use this skill for `tools/**`, `tools/scripts/**`, `tools/tests/**`, the
`i2pdctl` client, `routerinfo`/firewall generation, branding/doc-link helpers or
the Python-to-Perl migration. Use `openi2pd-packaging` for install manifests.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Project-maintained
general-purpose auxiliary scripts use Perl, with native Shell orchestration
where suitable; do not add Python, CPAN or runtime
downloads. The agent-knowledge validator and its Test::More contract suite
are Perl-owned too. The portability inventory has no Python-source exception;
include auxiliary modules under `scripts/lib/` without requiring a shebang.

## Inspect first

- `tools/CMakeLists.txt`, `tools/*.cpp`, `tools/common/`,
  `tools/firewall.hpp`, `tools/routerinfo.cpp`.
- `tools/scripts/` (`i2pdctl`, `validate-branding.pl`,
  `check-doc-links.pl`, `check-doc-nav.pl`,
  `update-packaging-metadata.pl`) and `tools/tests/` (including
  `update-packaging-metadata.t` and `maintenance-checkers.t`). Tooling owns
  these scripts; documentation consumes the link/branding results and owns
  docs content, while packaging owns the metadata values and layout.
- `tests/test-routerinfo-firewall.cpp`, tool inventory/smoke/regression CMake
  checks and `tools/README.md`.
- Relevant docs under `docs/tools/`, especially the changed tool and
  `docs/tools/provenance.md`.

## Reference sources

- [`../../../docs/tools/README.md`](../../../docs/tools/README.md) — tool
  inventory and usage.
- [`../../../tools/README.md`](../../../tools/README.md) — source-level tool
  conventions.
- [`../../../docs/tools/provenance.md`](../../../docs/tools/provenance.md) —
  imported upstream provenance and license boundaries.
- [`../../../docs/development/perl-migration.md`](../../../docs/development/perl-migration.md)
  — Perl replacement rules.
- [`../../../docs/torrent/security.md`](../../../docs/torrent/security.md) for
  torrent-related CLI/control boundaries.
- [`references/tooling-checklist.md`](references/tooling-checklist.md) — tool,
  firewall and Perl map.
- [`references/perl-inventory.md`](references/perl-inventory.md) — script,
  test-name, label and CI-consumer matrix.
- [`../../../docs/branding/assets.md`](../../../docs/branding/assets.md) and
  [`../../../docs/testing.md`](../../../docs/testing.md) — branding/link/nav
  static checks, asset mirror and pending visual checks.
- [`openi2pd-branding`](../openi2pd-branding/SKILL.md) — brand asset/validator
  ownership boundaries.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. CLI parsing, input validation and output formats;
2. firewall endpoint/rule generation and platform backends;
3. Perl scripts, their runtime dependencies and tests;
4. CMake inventory/install and packaging consumers;
5. docs/provenance claimed by the tool.

Ask for exact command names/options and test names. Do not let them run a tool,
Perl test, shell test or network command.

## Parallel implementation

- Split native tools, firewall renderers and Perl scripts by independent files.
  `tools/CMakeLists.txt` and `tools/common/` are shared interfaces; obtain
  coordinator review before changing them and do not edit them concurrently.
- The firewall endpoint model is shared by `firewall.hpp` and `routerinfo.cpp`;
  coordinate changes.
- Packaging manifests are owned by `openi2pd-packaging`.
- Keep docs/provenance with the tool change; do not copy upstream code without
  a license review.

## Perl

Read [`references/perl-inventory.md`](references/perl-inventory.md) before
changing a `tools/scripts/*.pl`, `tools/tests/*.t`, `android/tools/*.pl` or
`tests/interop/check-vectors.pl` path. Keep core modules unless the dependency
is already approved, use the same interpreter as CMake/CI, and keep failures
non-zero and visible. `i2pdctl` remains an I2PControl JSON-RPC client; it is not
a TUI client.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to tool input/output, exit behavior and non-obvious Perl transformations.

- Native tools stay portable C++23 with the existing `tools/common` helpers;
  avoid GNU-only assumptions and platform-specific includes outside guards.
- Validate addresses, ports, file sizes and option combinations before
  generating output or touching files.
- Firewall output must be deterministic, quote/escape correctly and remain
  scoped to the selected family/table/chain; never execute rules.
- Legacy `routerinfo -f` output remains compatible; new explicit backends are
  additive.
- Perl uses core modules only unless an approved dependency already exists;
  no CPAN, Python, network install or hidden download.
- `i2pdctl` defaults to HTTPS with a loopback endpoint; an explicit `http://`
  URL is a documented loopback-only cleartext opt-in, not a general cleartext
  mode. Do not add a browser console or a network listener.
- Preserve upstream provenance/license notices for imported tools.
- Keep tool names, CLI behavior and install paths unless a migration is
  approved.
- `scripts/validate-agent-knowledge.pl` and
  `tests/agent_knowledge_validator/test_validator.t` implement the shared
  validator contract with core Perl dependencies. Local mode inspects staged/unstaged plus
  untracked paths; range mode accepts explicit `--base`/`--head` SHAs. Its
  substantive-text heuristic and link/section checks are structural only; a
  reviewer must still assess whether the update records useful knowledge.
  Never let it execute repository code.

## Known issues and decisions

- Branding/link helpers (2026-12-31, static): `validate-branding.pl` checks the
  expanded inventory and recursive mirror, SVG vector/security constraints and
  canonical fills, aliases/pinned digests, palette/design-token JSON and CSS
  literals, platform palette literals and localized launcher strings according
  to its current source; re-read the script before claiming new coverage.
  `check-doc-links.pl`/`check-doc-nav.pl` cover docs links, nav and theme
  assets; the new mirrored guideline Markdown under
  `docs/assets/branding/guidelines/` may require coordinator/validator-owner
  allowlist alignment. `tools/scripts/sync-branding-assets.sh` is the safe
  canonical-to-mirror workflow; static-only sessions inspect and do not run
  helpers, validators, renderers or generators locally. Social-preview
  raster generation occurs only in authorized CI, never locally or in
  static-only sessions, and upload requires explicit authorization; no
  tracking/external badge/font services are added. Current visible labels and
  docs use exact `OpenI2Pd` while technical filenames/IDs, package/script
  names and historical records retain existing spelling; never global-replace
  lowercase `openi2pd`; supplied vector wordmark/logo artwork and
  `logo-original.png` remain unchanged. Keep `docs/design/`,
  `assets/branding/guidelines/` and `docs/assets/branding/guidelines/` copies
  byte-identical.

Check cgo flags on the joined build command in its named step. A
comment or another step cannot establish that the link requires the
exported symbol. Mutate the flags and source SHA evidence independently.

For an authorized formatting pass, use shfmt with Bash, two spaces
and indented cases (`-i 2 -ci`) for contrib/ci and PKGBUILD files.
Select Bash for ebuilds and the SAM version script, mksh for the
OpenBSD rc script and POSIX for the other maintained shell scripts.
Include sourced helpers without shebangs. Keep the Gentoo account
group array in sync with the packaging inventory and its fixture.

Run ShellCheck from the repository root with `-x -s sh` for the
interop scripts so their source directives resolve. With Bash
`pipefail`, capture filtered profile text before using `grep -q`.
Early pipe closure can turn a forbidden match into a failed pipeline.
Review PKGBUILD callbacks in makepkg context. It supplies srcdir
and pkgdir and sets pkgname to the current split package. Indexing
the original package list would misplace per-package notices.

In extended Perl patterns, preserve literal spaces and hash marks with
character classes or quoted operands. Review interpolated variables next
to brackets for accidental array access. Check both the positive fixture
and its mutations after splitting a parser into smaller functions.
- `update-packaging-metadata.pl` validates/updates Arch/Artix
  `PKGBUILD`/paired `.SRCINFO` alongside RPM, Homebrew, OpenBSD, man pages
  and `i2pdctl`, including version-derived `.SRCINFO` `depends`/`provides`
  values and `pkgrel`/epoch policy; `source_values` must be returned as an
  array reference (`\@expanded_sources`) and all updater-owned surfaces are
  checked before atomic writes. Keep `SOURCE_DATE_EPOCH` and Debian changelog
  date handling deterministic, and never let it publish, commit or invent a
  checksum. `update-packaging-metadata.t`,
  `scripts/packaging/check-packaging-inventory.pl`/`packaging-inventory.t`,
  `maintenance-checkers.t` and `perl-portability.t` are compile-free
  regressions; run them only in manual CI (validation/perl-quality and
  packaging static lanes). `check-workflows.pl` must keep all packaging
  workflows manual-only, SHA-pinned, permission-scoped and contract-checked
  (including Homebrew `--tap-formula`/canonical paths and packaging metadata
  write preconditions/patch intent-to-add). `check-doc-links.pl`/
  `check-doc-nav.pl` must keep every `docs/packaging/` page navigable
  (including `README.md` and `INIT-SYSTEMS.md`) and reject missing
  anchors/HTML; `packaging.yml` runs both.
- Check JUnit operands per invocation, including ctest.exe. Require a
  nonempty path. Inspect both the image loop and the upload list when
  adding sanitizer diagnostics.

- Keep trigger extraction on physical lines. Match reusable callers
  through job-level uses properties and run the same CTest command
  checks over workflows and composite actions. Check each command
  independently when several invocations share a shell line.

In android_split_errors reject a wrong argument count before reading
the first match. Test missing CMake forwarding in each Gradle invocation,
including the emulator. Scan all Perl::Critic file diagnostics even when
the first script accounts for most findings.

For tests/daemon-recovery.pl keep startup, crash recovery and fixture
mutation in separate phases. In END, localize the incoming child status
before reaping so waitpid cannot replace the driver's failure. A failed
exec in a forked child must use POSIX::_exit to avoid parent cleanup.
Review Perl::Critic after Test::More and retain the separate live soak.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main).
Review the i2pdctl user agent against libi2pd/version.h and check all
packaged roff .Os fields. Keep protocol banners and persisted formats
independent of product branding.

- Keep `routerinfo --export-reseed` separate from address listing.
  Listing disables reserved-range filtering to inspect documentation
  fixtures. Export requires signed public records, self exclusion and
  explicit consent. Preserve the existing-output refusal, minimum
  sample and independent offline reader in `test-reseed-outdated-bundle`.
  The ZIP writer in `tools/reseed.hpp` grants no SU3 signing authority.

In provisioning tools, close the randomness source before writing a
credential. Keep permission checks explicit with octal conversions.
Multi-account tests must compare results without revealing operands in TAP.

- Check OpenBSD dependent phases independently of VM setup and artifact
  upload. Removing one success gate must name that step even when
  its siblings use the same condition. Keep phase checks separate to
  preserve the Perl::Critic complexity budget.

A negative CLI case must check the documented exit code. When a CMake
driver captures stderr, scan it with the shared sanitizer report patterns
before accepting the result. Report only the operation and failure type
because child output can contain private tool operands.

When making a Perl checker regex free-spacing, escape literal spaces
and hashes and preserve capture order. Review the flags on interpolated
`qr` fragments where the patterns are defined. Keep the scanner's
matching grammar and source-contract mutations in sync.

For repeated source APIs, a single substring-presence assertion cannot
protect each consumer. Inventory complete closed call lines by receiver,
reject duplicate/unknown/unbounded calls, and witness separate negatives
for each admitted role. Never globally mutate all copies to hide a gap.


When a source-based workflow checker changes command spelling, search its
negative fixture operands too. Preserve a witnessed mutation before checking
refusal, and keep deadline, flag activation and cleanup controls independent.
A no-op mutation failing is a fixture defect, not a product runtime failure.


- Workflow policy pins both independent timer-check commands in the
  skills-static block, with command-removal mutations. The lexical timer
  checker combines a naming heuristic with concrete same-stem header/source
  declarations; aliases and C++ scope resolution remain review obligations.


- Windows crash-command checking is a closed grammar. When adding bounded
  code disassembly to the nonce-free probe, update its exact accepted line
  and negative maintenance fixture together. Keep stack/data-dumping
  alternatives rejected; code-only predecessor evidence is not attribution.


- Decode Markdown as strict UTF-8 before both Unicode slug/case folding and
  link extraction. Raw punctuation bytes can become false letters; applying
  decoding on only one side still breaks non-ASCII fragments. Reject read or
  encoding errors explicitly and retain encoded-path containment/NUL checks.
  Keep filesystem joins byte-valued, fragments Unicode, and diagnostics
  explicitly UTF-8. Cover non-ASCII parent directories as well as filenames;
  an ASCII fixture root can hide double encoding at the path boundary.

- A negative mutation that no longer matches its formatted fixture tests
  nothing. Require its substitution to succeed, then assert refusal. Scope
  layout-tolerant matching to the intended final list operand rather than
  weakening every escaped literal mutation or the production allowlist.


- For an authorized lint pass, inventory tracked Perl modules and fixtures
  as well as executable scripts. Resolve perlcritic's interpreter/module path
  before reporting it missing; keep external lint tools distinct from runtime
  dependencies. Perltidy/shfmt must preserve executable modes and avoid backup
  artifacts in the tree. Use the repository Critic profile and report every
  unresolved diagnostic instead of lowering severity or adding suppressions.

- Run the installed bulk formatters against a projection of tracked and
  intended untracked inputs. Compare its output to the pre-format snapshot
  before copying back, and preserve executable modes. The installed
  `validate-perl` wrapper defaults to severity 5 and discovers scripts by
  extension. Run `.perlcriticrc` separately and include the extensionless
  `tools/scripts/i2pdctl` to match the repository inventory.
  A format pass reports rewritten files as issues. Inspect those diffs,
  then run check mode to distinguish rewrites from outstanding diagnostics.
- Before replacing `return undef` with an empty return, check all callers.
  Scalar absence is preserved, but list-context cardinality changes.
- For OpenBSD rc.d templates, follow the real `rc.subr` with ShellCheck
  in an external projection when the host lacks that file. Its reads
  account for framework-owned variables. Fix assignments that remain
  unused with the framework in scope.


- Android maintenance producers join three inventories: recursive discovery,
  the expected script list in tools/tests/perl-portability.t, and both CMake
  syntax/Critic lists. A script present only in CMake still fails the CI
  parity suite. The compile-free tools inventory guard checks this Android
  seam without executing Test::More; full module/fixture parity stays in CI.

- Doc-link negative fixtures must use supported inline Markdown grammar.
  Reference definitions are deliberately ignored; a negative expectation
  alone does not prove the target reached containment. Pair missing-suffix
  symlink cases with an existing outside-target control and use absolute
  symlink destinations in temporary trees.

- Shell-policy scanning masks only literal setup-msys2 package scalars
  within that action's with map. Preserve line numbers; run blocks, unknown
  action schemas and executable-looking package input remain checked.
- Cygwin/MSYS can report an executable suffix while accepting extensionless
  POSIX wrappers. Search the native image first within each absolute PATH
  directory, then the wrapper. An earlier wrapper must win before a later
  system transport.
- Doc-link containment resolves physical prefixes before normalizing
  missing suffixes. Keep original-path existence checks separate, so
  missing/../existing and regular-file/.. paths cannot become valid links.

- Every CTest TAP file uses PERL_EXECUTABLE directly. A separately found
  prove wrapper can select a different interpreter through a shebang/BAT
  launcher. Preserve the same Test::More file, exit status and assertions
  when consolidating interpreter ownership; do not skip Unicode fixtures.

- Expanded script discovery can reveal omissions in the core-module
  allowlist, including Carp. Classify the imported module before changing
  dependencies; the portability check should cover all discovered imports
  without treating a standard diagnostic module as an external dependency.

- A standalone Test::More contract under tests/*.t needs both independent
  source discovery in perl-portability.t and the explicit syntax/Critic
  inventories. Updating only CMake creates a cross-platform inventory
  failure even when the new contract itself passes. Review both directions
  of discovery rather than weakening equality to a subset comparison.

- Review extended-regex changes by operand, preserving replacement spaces
  separately from pattern layout. Javadoc inline tags may contain spaces,
  hashes and angle brackets that must stay opaque to HTML validation.
  tests/android-javadoc-regex.t pins these cases through the file-based
  checker and remains wired to CTest plus the manual Perl-quality lane.

- Perl::Critic slurp findings should initialize the localized input record
  separator explicitly to undef, retaining its dynamic scope and restoration.
  Diagnostic accumulators must preserve the old push-count result when
  unpacking arguments and adding an explicit return. Do not apply /x to
  parser regexes mechanically: literal whitespace and hash characters require
  semantic review. Passing Test::More does not imply the analyzer lane passes.

- Source-documentation reviews of the knowledge validator must distinguish
  changed-path selection from instruction-content reads. Range mode uses a
  merge-base diff but validates the current checkout; it does not materialize
  a commit snapshot. Document its stable-checkout assumption and keep
  substantive-edit scoring separate from semantic relevance guarantees.

- Native catalog harvesting includes TUI tab/help tables, option prose and
  both terminal backends. Update isolated checker fixtures when adding a
  source authority. Ordered printf operands, duplicate plurals and multibyte
  trailing separators need negative fixtures; do not run that suite locally.

- Key generation can throw when the selected generator is unavailable or
  fails. keygen converts that refusal to its existing exit 2 before opening
  output; do not restore a different-algorithm fallback or expose provider
  exception operands. Cover every verification-only RSA name and numeric
  alias, normal process exit, empty stdout and absent output files. Review
  every CreateRandomKeys consumer when changing the library failure contract;
  vain already owns its enclosing search exception boundary.

- Native Win32 Perl can throw from an unimplemented `symlink` stub;
  trap only the fixture creation operation and report its capability
  reason while retaining traversal/discovery assertions on capable hosts.
  Do not use that limitation to skip Unicode or other path contracts.
  Catalog fixtures must be written in raw mode so Win32 newline
  translation cannot replace deliberate LF bytes with CRLF.
- Native Win32 Unicode worktree resolution remains an open validator
  portability issue. Git emits UTF-8 while native filesystem APIs may
  use the active codepage; an unflagged byte string does not identify its
  encoding. Do not adopt GetANSIPathName without checking its lossless
  roundtrip: absent 8.3 support it may substitute question marks. Keep
  Unicode contracts enabled and inspect their failure-only fixture-byte
  diagnostics before changing the shared filesystem/process boundary.

- Decode child results from Perl's documented wait word, not POSIX::WIF*
  helpers: native Win32 Perl can expose those names as throwing stubs.
  Preserve waitpid/spawn failure and POSIX signal outcomes separately from
  shifted exit values; do not interpret Win32 low bits as POSIX signals or
  let an abnormal nonzero status become exit zero. Keep synthetic normal
  exit/error cases and real POSIX signal fixtures in the runner regressions.
  A child can emit matching JSON before dying: validate the full terminal
  status before accepting output, and require successful pipe closure.

The lexical Doxygen checker distinguishes abstract parameter declarators
from named ones: standalone typedefs, qualified types, cv-qualified types
and builtin type combinations are unnamed but still count toward arity.
Keep negative named-operand and function-pointer fixtures alongside JNI
unnamed-class examples; never exempt a specific JNI type name to silence
a false positive. This checker does not resolve C++ symbol tables.
- Audit interpreter execution by operand role, not by a literal `-e` search:
  combined Perl flags, absolute/env interpreters, stdin/heredocs, generated
  fixtures and Shell documentation examples need review. `perl -c file`
  remains file-based validation. Keep executable test doubles in checked-in
  fixtures and pass paths as data instead of constructing source literals.
  The shell-policy checker is compile-free; its negative fixtures and helper
  behavior tests execute only in authorized CI.
- Cross-language validator reviews must cover Git NUL-delimited paths,
  staged/unstaged/range merge-base behavior, UTF-8 decoding, JSON null versus
  boolean/string/number types, TOML quoted path keys and safe child IO. Keep
  AK001-AK006, AKX001, schema and exit codes stable. Fixtures copy the complete
  validator module tree. CLI syntax/help wording can identify Perl, but policy
  results must preserve the contract. Do not restore a Python bootstrap.
- Registration commands share `ValidateRecordName`'s typed grammar failures
  and fixed `RecordNameErrorMessage` suffixes. Keep DEL, backslash and the
  255-byte limit visible in rejection diagnostics without echoing operands;
  validation precedes key/step-file reads. The boolean compatibility helper
  delegates to the same classifier. CLI regressions cover every registration
  consumer and the accepted maximum-length boundary; do not conflate this
  record grammar with DNS-label policy.

- The workflow checker reads the literal Windows debugger command file
  and allows only event description and code-location commands. Its
  maintenance regression copies workflow/action inputs into a temporary
  tree and rejects argument, local-variable and dump commands. Keep the
  checker offline; preparing the fixture is distinct from running the
  debugger or its regression suite.
- Perl::Critic's CI output must include the source path, line, column and
  policy. Numeric verbosity alone omitted filenames in the 2026-11-02 lane;
  `.perlcriticrc` now uses the named format fields so policy findings can be
  corrected by source without suppressing broad categories.
- A Perl/CMake format string never interpolates a caller value into the
  template; use `sprintf('%.*f', $precision, $size)`. Closed Win32 device
  names (`NUL`, `CON`, `COM1`..) are the device in every directory, including
  test fixtures.
- Win32 resolves `NUL`, `CON`, `AUX`, `PRN`, `COM1-9` and `LPT1-9` (any
  extension) as devices in every directory. A fixture named `nul.b64` reads
  EOF, the tool exits 0 and writes nothing, and the test can pass vacuously.
  Use compound stems, pin fixture bytes, and keep binary stdout in a file.
- `i2pbase64` decodes one quartet at a time so `=` terminates the stream and
  `data after padding` stays distinct across reads; unwritable key output is
  `Can't create <path>: the path must be a writable regular file` on stderr
  with each tool's documented exit status.
- A cross-read base64-padding fixture must use valid unpadded quartets in its
  prefix and one terminal padded quartet. Repeating `qg==` concatenates
  already-terminated values, so the decoder correctly reports data after
  padding; use a full unpadded quartet such as `qqqq` when sizing a decoded
  prefix at three output bytes per quartet.
- Never assert an `argv[0]`-bearing usage line; assert `usage: ` plus a
  synopsis token.

- `keyinfo` validates every section before the first stdout byte: an optional
  b33 offline-key batch is a successful summary with a stderr note, while
  structural corruption still fails. `-h` is stdout/0; usage and runtime
  errors are stderr/non-zero. The same split applies to `famtool`,
  `i2pbase64`, `regaddr_3ld`, `b33address` and `b33offlinekeys`; `verifyhost`'s
  verdict and `vain`'s prefix diagnostic are documented stdout exceptions.
- `routerinfo` disables transport reserved-range admission in its own
  process. It never dials. Firewall mode requires a public signed router
  and published endpoints, with a separate address policy. Reject empty,
  oversized and invalid input by position without revealing paths.
  `tools/common/key.hpp` owns `IsBlindableSigningKeyType()`.

- Maintenance scripts that capture a directory must clear `CDPATH` before
  `cd`; diagnostic output must not contaminate the path. SAM version mismatches
  must fail the script, not only print a diagnostic. The manual packaging CI
  fake-`nc` lane checks failure propagation; live bridge tests remain pending.
- Static interoperability vector validation treats `UNEXPECTED-PASS` as a
  non-zero result so stale `known_gap` markers cannot silently persist.
  Child-process test helpers must decode `waitpid` status with exit/signal
  predicates, retry `EINTR`, and fail on wait errors; an exit-byte shift alone
  can turn a signal death into success. POSIX signal/executable fixtures are
  skipped on Win32 when that process behavior is not portable.


- Signature-name normalization in `tools/common/key.hpp` uses a local ranges
  transform with unsigned-character input to `std::toupper`; keep mixed-case
  and underscore aliases covered by `tools-regressions` when editing the table.
- `i2pdctl` is an I2PControl JSON-RPC client, not a TUI client. Perl scripts
  use core modules or already-approved runtime modules; no CPAN/Python/Node
  downloads or hidden installs.
- Firewall tools render text only (`iptables`, `nftables`, `pf`, Windows) and
  never execute rules. Preserve address/port validation and quoting.
- Legacy `routerinfo -f` preserves IPv4 fragments but prefixes IPv6 rules with
  `ip6tables` to make family selection explicit (TOOL-012). The non-installed
  `routerinfo-fixture` helper creates a signed public RouterInfo only in CI;
  `tools-smoke` exercises the production CLI without checked-in private keys.
- `routerinfo` buffers the run until every input parses. Malformed input
  must leave stdout empty. A write failure can leave partial output, so
  require a successful exit before using a saved file. Keep `--help` on
  stdout and usage errors on stderr. Count distinct selected endpoints
  against the 4096-rule budget after deduplication and family filtering.
- Restrict ordinary IPv6 to `2000::/3` with the reserved ranges below,
  including `2001::/23`, excluded. Permit `0200::/7` only for NTCP2 with
  explicit `-6 -y`. Keep the four documentation ranges for signed fixtures.
- Special-purpose addresses are not public peers: NAT64 `64:ff9b::/96`, 6to4
  `2002::/16`, Teredo `2001::/32`, discard `100::/64`, `3fff::/20`, benchmark
  `198.18/15`, IETF `192.0.0/24` and 6to4 relay `192.88.99/24` are rejected.
  The `192.0.2/24`, `198.51.100/24`, `203.0.113/24` and `2001:db8::/32`
  documentation ranges stay allowed because the signed fixture uses them.
- nft table/chain identifiers reject keywords, a leading `_` and hook names;
  `IsSelectedByFamily` fails closed on an unknown family. PF labels are limited
  to 64 bytes including the NUL. The public tag can use 48 bytes for
  NTCP2 or 49 for SSU2. A second apply of a deterministic Windows `-Name`
  can fail. Keep `~` from the Base64 prefix. Inspect existing rules first.
- Revalidate manually constructed endpoints in `IptablesLegacy`,
  `Iptables`, `Windows`, `Pf` and `Nftables`. Keep literal quotes around
  nftables comments across the shell boundary.
  `EscapePowerShell` strips CR/LF as defense in depth.
- `references/perl-inventory.md` maps scripts, tests, labels and consumers;
  update it when a script, interpreter requirement or CI consumer changes.
- Perl/tool install, portability and live firewall tests remain pending manual
  CI.

- `autoconf_i2pd` is the interactive tool that uses the shared `i2p::i18n`
  catalogs (en/es/ru/zh-Hans) and reads a token for the yes/no answer so
  multibyte `s`/`д` work. Other CLI output, usage and machine-readable
  (`host=dest#!action=`) lines stay English; standalone tools resolve the
  environment on first translation.
  Keep the 4096-byte token limit independent of the delimiter. Test the
  last SSU proxy answer with LF, CRLF, trailing whitespace and EOF so the
  printed configuration and save prompt can be checked independently.
- Never translate protocol/config identifiers or data labels that scripts
  parse. The i18n checker rejects such keys and `i2pdctl.t` pins its English
  argparse text.

- Key I/O belongs to `tools/common/keys.hpp`: exact-consumption
  `LoadPrivateKeys`, `SecureBuffer`, and `SavePrivateKeys` over
  `fs::AtomicWritePrivate`. Never `O_TRUNC`/`ofstream` a key path. Tools that
  can name their own input call `SameFile` and refuse; `autoconf_i2pd` uses
  `fs::AtomicWrite` only after a complete save answer. Check the counted
  input for NUL before any C-string conversion. In tools-regressions keep
  EOF distinct from an explicit blank line selecting the default path.
- One `CryptoGuard` from `common/crypto.hpp`; no local clone or manual
  `InitCrypto`/`TerminateCrypto`. `x25519` uses core `X25519Keys`; numeric
  options use `ParseBounded`.
- Link `libi2pd` only; `autoconf_i2pd` alone links `libi2pdlang`. The getopt
  shim is Windows-only (`I2PD_TOOLS_GETOPT_TEST` builds the host test).
- Inventory parity: the CMake list, docs nav, Debian/RPM specs and workflow
  loop are one contract, checked by `tests/check-tools-inventory.cmake`. Add a
  per-tool doc page when adding a target. `contrib/upstream/tools-files.txt`
  lists upstream imports only; the Perl `i2pdctl` rewrite is fork-owned.
- CLI: explicit help is exit 0 on stdout; usage/runtime errors are stderr with
  a documented code; data/machine output stays on stdout; `regaddr_3ld` emits
  one LF-only record. `tools-cli`/`tools-getopt` are the focused tests.

- Perl helpers use a short POD header (purpose, options, I/O, exit codes,
  dependencies, portability) and inline comments only for non-obvious regex,
  transforms, retries or atomic writes. Shell helpers follow the POSIX rules in
  [`docs/source-documentation.md`](../../../docs/source-documentation.md).


- `CryptoGuard` retains the provider initialization outcome and exposes an
  explicit boolean check. Every consumer must reject a false guard before
  constructing keys, loading credentials or emitting results; help paths
  remain independent of provider availability. The guard still owns cleanup
  after failure. `tools-inventory` pins the guard and every consumer's early
  rejection without requiring a broken provider on the runner. A real
  missing-provider invocation remains pending manual CI.
- `vain` writes explicit help to stdout/0 and rejected invocations to
  stderr/1, including missing patterns and unsupported signatures. Keep
  `tools-cli` stream assertions and the `tools-regressions` no-operand status
  aligned; neither regression may start a probabilistic vanity search.
  Default collision names retain the winning address before their numeric
  suffix. Candidate checks do not reserve names: the shared private writer
  still requires a trusted parent directory, and collision publication needs
  manual CI coverage separately from deterministic CLI validation.


- `LoadPrivateKeys` lives in `i2p::tools` (`tools/common/keys.hpp`); a tool
  outside that namespace must qualify the call. The `b33offlinekeys` target
  exposed this only after the earlier build blockers were removed (CE-010).

- Every `CryptoGuard` declaration is a contract, regardless of variable
  name: the inventory checker derives the identifier and requires the fixed
  stderr rejection plus exit 1. `verifyhost` keeps `Valid destination` on
  stdout and every rejection on stderr; empty stdout means "not verified".
- The Perl syntax sweep and critic target are inventories: every maintained
  `.pl`/`.t` except `i2pdctl` (dedicated syntax target) must appear in both.
  `perl-cpp-comment-integrity` is registered by `tools/CMakeLists.txt`.
- The catalog unescape is one left-to-right pass for `\n`, `\t`, `\"` and
  `\\`; never apply ordered substitutions that reinterpret a literal
  backslash. Static Debian scripts follow the main package's phase policy,
  including a `triggered)` branch and non-zero unknown phase.

- `tools/common/secret.hpp` owns bounded `--secret-file` loading for
  `b33address`, `b33offlinekeys` and `keyinfo -b`: the file holds the base64
  `i2cp.leaseSetSecret` value, is decoded by the router parser, and all
  representations are wiped and never logged. `--secret-file` without `-b`
  is a usage error and an invalid secret exits without output.
- Perl static checkers are syntax-checked before dispatch. Under `/x`,
  literal spaces in regexes are ignored (use `[ ]` or `\s+`), `#` starts a
  comment, `@` interpolates even in double-quoted diagnostics, and CMake
  regexes lack non-capturing groups. Allow only exact dependency tokens such
  as Fedora `policycoreutils-python-utils` when scanning for interpreter
  invocations; Arch `perl` package dependencies need a versioned token such
  as `perl>=5.16` so the shell policy checker does not treat a package name as
  an inline interpreter command.

- The December 2026 CI hardening keeps `check-workflows.pl` grammar-based
  (all block-scalar forms, `github.event.inputs`, inline write permissions,
  CTest `-j` and security ref resolution) and `maintenance-checkers.t` carries
  negative fixtures for each rule. `arch-build-test.sh --self-test` covers
  namcap/package-set/temporary-path failures; packaging inventory enforces
  only 64-bit Android ABI offsets and source-only audit tables.
  Never suppress a checker failure with a broad regex, uneven fixture, or
  host-relative path assumption.
## Do not

- Do not compile, run tools, Perl/prove/shell tests, firewall commands,
  sanitizers, project scripts, validators or compiler `-fsyntax-only`
  locally. Prepare compile-free structural checks for manual-only CI and use
  only static source inspection and read-only Git checks locally.
- Do not add Python, CPAN, Node, a runtime download or a hidden checkout.
- Do not add an HTTP/web admin console or cleartext torrent/RPC path.
- Do not execute generated firewall rules or require root in a test.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

Parenthesize adjacent Perl list operators in diagnostic lists. Check
HTML and Markdown labels separately and count only present allowlisted
pages outside navigation in the maintenance fixtures.

- Keep `tools-inventory`, `tools-smoke`, `tools-regressions`,
  `perl-install-layout`, `test-routerinfo-firewall` and `tools/tests/*.t`
  coherent.
- Register labels `tools`/`perl`/`security` as appropriate.
- Add malformed CLI/input cases for address, port, file and option parsing.
- Prepare packaging install-layout checks when a tool is added/renamed.
- Record tool execution as pending until the manual Linux/Windows/OpenBSD job
  runs; static help/version inspection is not execution.

- `i2pdctl` diagnostics are terminal-safe: `_display()` escapes control and
  non-ASCII bytes and the invalid-choice message does not add Python-argparse
  quotes. Tests must match the actual unquoted wording rather than the former
  argparse output.

- CMake test scripts must use valid quoted-argument escapes: `\.` and `\0`
  are invalid (and CMake cannot store NUL). Use `\\.` for a literal regex dot
  and let base64 decode an `AAAA` payload to NUL bytes instead of embedding
  one in the script.
- Compile-free lexical Perl checks may protect source syntax across platforms;
  fixtures must cover comment tokens inside ordinary, escaped and raw strings
  so delimiters are recognized in lexical context rather than by grep alone.
  Keep maintained-source traversal explicit and prune vendored/generated
  trees; wire the check into the manual static CI job without executing it
  locally under the repository's no-test policy.
- `perl-install-layout` covers both component ownership cases: `Tools` owns
  the licence only when documentation is disabled; otherwise install
  `Documentation` into the same private prefix before asserting it.
- `tools/scripts/update-packaging-metadata.pl` is the maintained core-Perl
  packaging metadata synchronizer and `tools/tests/update-packaging-metadata.t`
  its fixture suite. It checks by default and updates atomically only with
  explicit `--write`, `--version` and a verified `--source-sha256`; it never
  downloads assets, fabricates checksums, runs Git or rewrites historical
  release records. Keep its inventory entries in `tools/CMakeLists.txt`,
  `tools/tests/perl-portability.t`, `docs/development/perl-migration.md` and
  the manual Perl-quality workflow synchronized; it is also used to update
  the Linux-only Homebrew formula/tap copy on release publication.

## Tracking

When extracting Make recipes into command drivers, audit source contracts
for literals that moved with the implementation. Check delegation in the
Makefile and destinations in the helper separately; joining their texts
can let an unused helper conceal a missing call. OpenBSD's installation
contract covers all three phases (`dirs`, `data`, `script`) in
`tests/check-services.cmake`; mock argv coverage lives in
`tools/tests/make-drivers.t`. A passing source contract does not prove
installation succeeded on OpenBSD.

Use `TOOLS`/`FW`/F and `PERL`/Perl. Record command/tool, input boundary, output
format, tests and install consumers. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Tooling and firewall checklist](references/tooling-checklist.md)
- [Perl inventory](references/perl-inventory.md)
- [Tools documentation](../../../docs/tools/README.md)
- [Perl migration](../../../docs/development/perl-migration.md)
- [Global policy](../../../AGENTS.md)

For focused Perl::Critic cleanup, preserve significant whitespace in
extended regexes and keep invalid-input controls beside the positive
fixtures. Assemble a complete log record before opening its append handle
and check both write and close status. Keep the full-profile and focused
results separate in tracking.

When refactoring an accepted Javadoc mutation fixture, assert that the
expected literal changed before invoking the checker. For pipe-based
fixtures, retain both the close result and the full wait status.

For a mock command fixture, construct the child environment in a local
hash before installing it with `local %ENV`. Keep inherited-variable
removal and explicit fixture overrides in that order. When separating
comment tokenization from the scanner, retain a multiline raw-string
case that checks the following diagnostic line number.

Check shortcut commands that return before the ordinary option loop
against the same CryptoGuard failure contract. Use a dedicated helper
after input validation so provider failure stays distinguishable from
a path or format failure and never prints an operand.

For SAM account changes, keep the locked descriptor in the replacement
routine through the final identity check and rename. Test duplicate
rejection with an available staging directory so a collision cannot
accidentally satisfy the negative case.

Keep `tools-common`, `tools-hardening`, `tools-getopt`, `tools-cli`,
`tools-smoke`, `tools-regressions` and `tools-inventory` registered on
every platform that builds tools. Add behavior regressions to the
appropriate existing target rather than leaving a new fixture file
unreferenced; preserve the sanitizer report pattern on each test.
`famtool` requires `-n family` for every mode, including `-V`, and its
usage synopsis, man page, docs and CLI test must agree. Documentation must
distinguish installed `i2pdctl` from source-only helpers such as
`tools/scripts/provision-client-auth.pl`.
