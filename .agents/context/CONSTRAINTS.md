<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->
# Engineering constraints

## Hard rules

- Do not create commits, pushes, tags, releases or publications unless the
  user has explicitly authorized the coordinator for that specific operation
  in the active prompt. Authorization does not carry over to another prompt.
  Subagents never create commits, pushes, tags, releases or publications.
- Only the coordinator MAY create worktrees or temporary commits, and only
  after explicit user authorization for that operation in the active prompt;
  subagents MUST NOT create worktrees, temporary commits, commits, pushes,
  tags or releases.
- Use the configured Git identity and signing configuration. Never add
  agent authorship, co-authorship, generated-by or co-author trailers to
  commits, tags, notes or release metadata.
- Preserve and inspect historical GitHub Actions evidence with read-only
  `gh`; never dispatch, rerun, cancel, publish or mutate remote state
  without explicit authorization in the active prompt for that operation.
- Do not overwrite existing modifications. Inspect `git status` and `git diff`
  before editing.
- Do not edit files outside the assigned scope.
- Do not modify `.agents/tracking/TODO.md`, `ROADMAP.md` or `.agents/tracking/PROGRESS.md` unless the coordinator
  explicitly assigns a tracking update; subagents report proposed rows to the
  coordinator.
- Do not reintroduce GNU make, the HTTP admin console, web assets, submodules
  or hidden downloads.
- Keep every CI workflow manual-only (`workflow_dispatch` entry workflows and
  dedicated `reusable-*.yml` `workflow_call` workflows called only by them),
  including the
  maintenance gate in `.github/workflows/agent-maintenance.yml`. No other trigger is allowed.
- Optional Windows desktop applications reuse the shared platform adapters,
  protected named-pipe/ACL contracts and fail-closed capability vocabulary;
  never expose local IPC remotely or weaken the Windows 10+ backend for
  ReactOS/FreeDOS. Those experimental platforms are not validated and must
  not acquire release workflows, artifacts or toolchain files without reviewed
  evidence; keep local IPC out of remote-client designs.
- Preserve copyright, license, SPDX, NOTICE and upstream provenance.
- Do not weaken `pledge`/`unveil`, cryptographic checks, signature/AEAD
  verification, anonymity, sandboxing, privilege separation or untrusted-input
  limits for compatibility, parity or interoperability.
- Provider failure must abort the randomness-dependent operation. Never
  substitute clocks or counters for unavailable provider output, and keep
  publication blocked after failure. Zero remains a valid random seed;
  readiness must not be inferred from a nonzero value.
- Never log, format, echo or retain passwords, private keys, seeds, tokens or
  complete credential-bearing protocol operands. Log only the operation and a
  non-secret outcome; add a regression whenever a secret crosses a parser.
- Every asynchronous callback must carry explicit lifetime authority. Raw `this` is forbidden
  when cancellation, shutdown or owner removal can precede
  completion; use weak/shared ownership plus stopped/generation checks and
  make restart semantics explicit. Stop must close every accepted/pending
  resource and share an admission barrier with handler publication; a stopped
  event loop is not a drained callback queue.
- Network and local-control services must bound concurrent connections,
  queued state and authentication artifacts. Handshakes, headers, bodies and
  writes require cancellable deadlines; never perform a blocking read on an event-loop thread.
- Authenticate IPC records before generating refusal replies or consuming
  peer violation budgets. Nested refusal writes share the receive operation's
  absolute deadline; rejecting a frame must not create a fresh wait budget.
- Translate trusted presentation labels or closed status vocabularies, never
  arbitrary rendered rows, user operands or remote diagnostics. Treat format
  operands as data and preserve their ordered native printf types.
- Security-sensitive files must be created or replaced through one validated,
  no-follow/atomic operation with private permissions. Never chmod a pathname and reopen it for secret output.
- Do not change I2P wire formats or persisted formats without a specification
  reference and migration.
- Static analysis is not dynamic validation. State clearly what was not run.


## Visual identity

- The official product display name is **OpenI2Pd** (capital O, lowercase pen,
  capital I, digit 2, capital P, lowercase d; no space/hyphen; never
  translated) with the supplied geometric node/tunnel mark. Use exact
  `OpenI2Pd` in current human-readable interfaces and documentation, including
  README/docs prose, visible labels, dialogs/notifications/About/accessibility
  text, localized strings/store metadata, new release notes/changelog entries
  and man-page prose. Technical identifiers retain their existing spelling:
  executables/tools (`i2pd`, `i2pd-tui`, `i2pd-mail`, `i2pd-irc`,
  `tools/i2pdctl`), package names/revisions, configuration/data paths,
  service/unit/account names, CMake targets/options/namespaces, IPC/protocol
  identifiers, persisted formats, `OPENI2PD_*` variables,
  repository/artifact/workflow names, icon/desktop/AppStream IDs,
  `dev.uhden.i2pd`/namespace/actions/style identifiers, the frozen
  `open-i2pd` token, Ruby `Openi2pd`/Perl `Openi2pd::` namespaces and existing
  `OpenI2Pd` technical identifiers. Never global-replace lowercase `openi2pd`;
  historical prose, release notes, changelog entries, audit/provenance
  records, prior tags and artifacts retain their original spelling. Keep the
  supplied canonical vector wordmark/logo artwork and `logo-original.png`
  unchanged (no vector-wordmark redesign or retyping in this release);
  terminal live-text marks and SVG accessible titles use `OpenI2Pd`. Do not
  redesign the mark, replace it with the old i2pd/PurpleI2P artwork, or invent
  a new brand. The visual manual is `docs/design/BRAND-GUIDELINES.md` with
  `DESIGN-SYSTEM.md`, `ICONOGRAPHY.md` and `SOCIAL-PREVIEW.md`.
- Canonical brand assets live under `assets/branding/`; `docs/assets/branding/`
  is a byte-identical documentation mirror synchronized with
  `tools/scripts/sync-branding-assets.sh` only in authorized environments.
  Static-only sessions never run the sync helper or renderers/generators.
- `assets/branding/colors.md` is the single numeric color source, with
  `colors/palette.json`, `colors/palette.css` and `design-tokens.json` as
  machine-readable exports. Use semantic tokens, not arbitrary brand hex
  values, in Android, TUI, docs and packaging. Target WCAG 2.2 AA (4.5:1 text,
  3:1 UI/graphics/focus); never rely on color alone.
- SVG masters must stay real vector geometry: paths/shapes and viewBox, no
  embedded raster, no live text/fonts/scripts/remote URLs, no runtime font or
  icon-font dependency, and no automatic pixel-to-thousands-of-polygons
  tracing. Use explicit light/dark/monochrome/high-contrast variants instead
  of filters or automatic inversion.
- `assets/branding/logo-original.png` is the supplied reference and must not be
  modified; it retains embedded C2PA/generative-origin metadata and its pinned
  SHA-256. Do not claim exclusive human authorship of it. Preserve copyright,
  license, attribution and technical identifiers; `open-i2pd` remains a frozen
  technical token only. Keep the supplied canonical vector wordmark/logo
  artwork unchanged in this release.
- Android uses Material 3 Expressive Views/Java 25 with canonical adaptive/
  monochrome/reference icons, system/light/dark/OLED/high-contrast/dynamic
  color rules, accessible labels and no legacy PNG mipmaps. The TUI uses the
  `OpenI2Pd` live-text token and semantic roles with `NO_COLOR`,
  monochrome/contrast cues and 8/16/256/truecolor fallbacks, not a bitmap logo.
  Optional clients share terminal/app rules and do not invent a separate mark.
- Documentation/GitHub uses the light-on-dark logo on the navy MkDocs sidebar
  or a contrast plate, self-contained `--oi-*` CSS tokens, no external fonts/
  scripts/tracking/badge bloat; social-preview raster generation occurs only
  in authorized CI, never locally or in static-only sessions, and upload
  remains an explicitly authorized maintainer action. Keep screenshots
  sanitized: no private keys/identities/paths/tokens; do not present inherited
  purple i2pd web-console media as current OpenI2Pd UI.
- ReactOS and FreeDOS remain non-validated experimental boundaries with no
  release art; any future FreeDOS client is ASCII-only with no validated visual
  adaptation.
- Keep protocol names, binary names, configuration/data paths and persistence
  formats unchanged unless a separate migration task is approved.

## Licensing

- First-party source, configuration and script headers use the short
  `See the LICENSE file at the top of the project tree...` reference. Do not
  reintroduce duplicated project copyright/SPDX boilerplate; the legal terms
  live in `LICENSE` and provenance remains in repository history.
- Imported documentation is BSD-3-Clause under the terms in `LICENSE` and
  `docs/LICENSE`;
  fork-authored documentation uses the same BSD-3-Clause terms. Documentation
  SPDX declarations must agree with that license. `NOTICE` records the
  inventory and must be installed with the documentation.
  Third-party files retain their own notices; do not relicense Apache-2.0,
  BSL-1.0, Windows SDK, OpenBSD ports or imported components.
- Preserve `LICENSE`, `NOTICE`, third-party license text and upstream
  provenance.

## Modern language utilization policy

Demonstrating modern C++23 and Java 25 is an explicit project objective, not
only a compatibility requirement. Prefer modern language facilities and
well-scoped object-oriented/generic abstractions even when an existing
procedural implementation already works and no performance gain can be
measured. Do not reject an abstraction solely because it adds lines, and do not
preserve an older style only because it is familiar.

Use the following deliberately, with contracts, ownership and tests:

- C++: RAII and move semantics, explicit smart-pointer ownership,
  `constexpr`/`consteval`/`constinit`, concepts/constraints, variadic templates
  and folds, structured bindings, `std::optional`/`variant`/`any`/`expected`
  (including the portable `i2p::expected` shim), `span`/`string_view`, ranges
  and views, generic lambdas/deducing `this`, three-way comparison, `chrono`,
  `jthread`/stop tokens, and `source_location`/attributes where supported.
- Java/Android: records, sealed interfaces/classes, exhaustive pattern
  matching and switch expressions, text blocks, lambdas/method references,
  functional interfaces, generics, streams/collectors, `Optional`, modern
  collection APIs, and modern concurrency only where the Android API level
  and desugaring provide it.
- OOP: abstract interfaces and dynamic/static polymorphism, composition,
  nested types, special constructors/destructors, operators, templates/CRTP,
  type erasure, factories and Strategy/Observer/State patterns when they have
  a clear contract. Do not turn every function into a class.

Availability is part of correctness. The supported floors are GCC 13, Clang
17, MSVC 19.35, OpenBSD base libc++/LibreSSL and Android minSdk 29 with source
level 25. `std::format`/`std::print`, `std::mdspan`, `<stacktrace>`,
`<generator>`, `<flat_map>`, coroutines, executors and modules are not assumed
unless a compile probe and the manual CI matrix actually provide them. Java 25
virtual threads, scoped values and structured concurrency remain guarded
library APIs on Android; source-language features do not make them available.
Never present an experimental or unavailable feature as functional and never
lower the C++ or Java language level silently.
For shared-owner publication, reuse the capability-selected AtomicSharedPtr
wrapper rather than assuming atomic<shared_ptr> from C++23 mode. Exercise its
explicit mutex backend without changing feature macros across translation
units; owner retirement must not run reentrant destructors under its lock.

Preserve wire/persisted compatibility, anonymity, cryptographic guarantees,
privilege separation, OpenBSD/LibreSSL and OpenSSL 4.x support. Refactors may
temporarily break internal interfaces; final validation is deferred to manual
CI. Update the feature matrix in `docs/cpp23-migration.md` and
`docs/android-java25.md` when a facility is adopted or rejected.

## Persistent project constraints

- Native code is C++23; CMake is primary and the root Makefile is a POSIX
  front-end using Ninja. GNU make must not be reintroduced.
- Android source/target is Java 25; a build JDK is not a runtime and no JDK may
  be bundled in the APK. Material Design 3/Views/Java is preferred; no
  Kotlin/Compose migration was requested. Java 25 source features do not imply
  that JDK 25 library APIs exist on API 29+.
- The torrent console is native ncursesw on POSIX and a Win32 console/VT
  backend over a local named pipe on Windows. No HTML/CSS/JS console,
  Node/V8/QuickJS, browser bridge or cleartext torrent path.
- Functional-parity reviews compare the pinned official Java source and
  applicable specifications against the complete native/TUI/Android paths.
  Record exact source revisions and distinguish static source comparison from
  dynamic interoperability; preserve the native UI and typed control boundary.
- General-purpose auxiliary scripting uses Perl, including the shared
  agent-knowledge validator and its black-box Test::More contract suite.
  Native Shell remains appropriate for portable command orchestration.
  Reject maintained Python sources, shebangs and embedded execution;
  historical provenance and third-party tool language descriptions do not
  authorize a runtime dependency. No CPAN/runtime downloads.
  Perl ownership includes `tools/**` (including `tools/scripts/*.pl` and
  `i2pdctl`), `scripts/*.pl`, `scripts/lib/**`, `android/tools/*.pl`,
  `i18n/*.pl`, `tests/interop/*.pl`, `tests/agent_knowledge_validator/*.t` and
  their tests/docs.
- Shell, Make recipes and executable configuration must invoke Perl files,
  not interpreter source operands, stdin programs or heredoc code. Prefer
  native Shell for simple operations. Keep Make recipes declarative and
  delegate control flow to source-controlled helpers without eval; preserve
  prerequisite ordering, overrides and framework-specific install authority.
  File-based syntax checks are distinct from inline source execution.
- Build, test, packaging, release-validation and maintenance workflows are
  manual-only (`workflow_dispatch`, plus `workflow_call` only in dedicated
  reusable workflows invoked by manual workflows). Actions are SHA-pinned and
  checkout credentials are not persisted.
- OpenBSD is first-class; do not weaken pledge/unveil or LibreSSL support.
  Supported crypto floors are OpenSSL 3.0.2–4.0.x and LibreSSL 4.0+ with
  `TLS_method()`; do not reintroduce removed pre-4.0 APIs.
- The official languages are English, Spanish, Russian and Simplified Chinese
  (`zh-Hans`); user-facing UI text ships in all four with English as the source
  catalog and fallback. Repository documentation, code comments, agent
  instructions and commit messages remain technical US English unless a
  separate documentation translation is approved; the coordinator's direct
  final user-facing report is Spanish as required by the permanent policy.
  Protocol keys, configuration keys, IPC verbs and payload fields, persisted
  formats, log/JNI status tokens and other internal identifiers are never
  translated. Traditional Chinese is an optional
  `zh-Hant` variant only with verified translations; never present Simplified
  text as Traditional. Documentation is Markdown/MkDocs-compatible; no HTML
  pages, JavaScript or web assets.
- Do not claim full privilege separation until network/router/verifier
  workers, complete storage authority and negative capability tests exist and
  pass. The log worker has historical Linux runtime evidence; the opt-in
  payload-storage, router-storage and Android SAF broker boundaries are
  implemented statically and remain pending CI/device validation.
- Keep documented resource bounds unless a threat-model and migration update
  approves a change: 64 KiB IPC frames/8 KiB text, 1 MiB HTTP proxy headers,
  8 MiB torrent metadata with 16 KiB chunks, and the 8192-record log queue.
- Preserve copyright, license, NOTICE, third-party attribution and upstream
  provenance; do not reintroduce duplicated project SPDX boilerplate.

