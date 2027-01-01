---
name: openi2pd-i18n
description: Use when adding or changing UI translations, language selection, native/Android catalogs, locale fallback or translated-resource tests, excluding documentation translation and protocol/internal identifiers.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: I18N skill.
-->

# openi2pd internationalization

Keep the desktop catalogs in step with the Win32 status formatter,
menu and generic tray message. `WindowText.h` accepts explicit multiline
layout only where needed. Preserve the caller's console encoding.
The installer selects packaged message files independently. Check
English fallback, previous-language upgrades and the `zhHans` installer
identifier against the [Windows guide](../../../docs/packaging/WINDOWS.md).
Keep `zh_CN` and `zh_SG` desktop entries separate from Android resources.

## Activate when

Use this skill for user-visible text in the native TUI, HTTP proxy pages, daemon
messages and Android resources, including locale selection, catalogs, plural
forms, UTF-8 width handling and translation tests. Route protocol/wire changes
to `openi2pd-i2p-interop`, privilege-separated IPC to `openi2pd-privsep`, and
documentation translation to `openi2pd-documentation`.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The official UI locales
are English (`en`, source/fallback), Spanish (`es`), Russian (`ru`) and
Simplified Chinese (`zh-Hans`). `zh-Hant` is optional only with verified
translations.

## Inspect first

- Native catalog: `i18n/I18N.h`, `i18n/I18N.cpp`, `i18n/I18N_langs.h`,
  `i18n/English.cpp`, `Spanish.cpp`, `Russian.cpp`, `ChineseSimplified.cpp`.
- TUI boundary: `tui/main.cpp` (`SetLanguage`, `PutLine`, `DrawHeader`,
  `DrawStatus`, `TerminalUnix.cpp`), `tui/TuiClient.*`,
  `tui/TuiClientWin32.cpp`.
- Android: `res/values/strings.xml`, `values-es`, `values-ru`,
  `values-zh-rCN`, `res/xml/locales_config.xml`, `build.gradle` locale filters,
  `SettingsFragment.java` language preference.
- Tests and checks: `tests/test-i18n-format.cpp`,
  `tests/test-i18n-locale.cpp`, `tests/check-i18n.cmake`,
  `i18n/check-i18n-catalogs.pl` (key/plural coverage authority) and
  `android/tools/check-android-locales.pl`.
- Current `.agents/tracking/TODO.md`, `ROADMAP.md` and `.agents/tracking/PROGRESS.md` rows for this subsystem.

## Reference sources

- [`references/locale-matrix.md`](references/locale-matrix.md) — locale tags,
  resource directories, plural categories and source files.
- [`references/identifier-boundary.md`](references/identifier-boundary.md) —
  strings that must never be translated.
- [`../../../docs/android-java25.md`](../../../docs/android-java25.md) — Java 25
  source/runtime and per-app locale constraints.
- [`../../../docs/cpp23-migration.md`](../../../docs/cpp23-migration.md) — native
  language/catalog and UTF-8 decisions.
- [`../../../docs/testing.md`](../../../docs/testing.md) — CTest labels and
  manual validation matrix.
- [`../../../docs/design/BRAND-GUIDELINES.md`](../../../docs/design/BRAND-GUIDELINES.md)
  and [`../../../docs/i18n.md`](../../../docs/i18n.md) — untranslated product
  name and accessible icon/control labels.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for the exact visible
strings, their call sites, placeholders, plural needs, layout width, and whether
the text crosses a protocol/IPC boundary.

## Parallel implementation

- Keep native catalogs (`i18n/*.cpp`) and Android resources in separate
  workstreams; they have different storage and build paths.
- The coordinator owns `AGENTS.md`, `.agents/skills/README.md`,
  `tests/check-agent-skills.cmake` and shared CMake changes.
- Do not translate protocol fields, IPC verbs, configuration keys, log/JNI
  tokens or persisted values. Translate presentation text at the UI boundary.
- A new official language requires all four native catalogs, all Android
  catalogs, locale metadata, the static check and the manual test lane.

## Conventions

- Keep English, Spanish, Russian and Simplified Chinese (`zh-Hans`) as the
  permanent official languages; repository documentation and comments stay US
  English and final coordinator reports to the user are Spanish, not UI
  translations.
- English source strings are the native catalog keys; translations must preserve
  every printf conversion in count and type. Use positional Android tokens
  (`%1$s`, `%2$d`) and never add a bare `%s`.
- Native catalogs use Russian one/few/many forms, Spanish two forms and one
  Simplified Chinese form. Android uses one/other for English,
  one/many/other for Spanish, one/few/many/other for Russian,
  and other only for Simplified Chinese.
  Do not add a synthetic Chinese `one` item: Lint reports it as unused.
- UTF-8 without BOM, LF endings and natural target-language terminology.
  Product/protocol identifiers and file names stay verbatim.
- Android uses `values/` (English source), `values-es`, `values-ru`,
  `values-zh-rCN`; `locales_config` uses `zh-CN` and `localeFilters` uses `zh-rCN`
  with `zh-CN` as the per-app tag. `values-zh` alone is forbidden because it
  would also match Traditional Chinese.
- Fastlane store metadata under `android/fastlane/metadata/android/` keeps
  the same four locales (`en-US`, `es-ES`, `ru-RU`, `zh-CN`) with the exact
  `OpenI2Pd` product title and no added download claims; those text fixtures
  are listed in `docs/file-headers.md` and their translations remain pending
  editorial review.
- Optional application sources `mail/main.cpp` and `irc/main.cpp` are harvested
  by `i18n/check-i18n-catalogs.pl`; every new visible `tr(...)` key, including
  OTR SMP states/prompts, mail contacts, search and staging recovery, must be
  added to Spanish, Russian and Simplified Chinese alongside the source.
- TUI `Put` takes terminal columns, not bytes; use `DisplayWidth`/`FitUtf8`
  and never advance tab layout by `std::string::size()` for translated text.
- Native selection precedence: explicit `--lang` / configuration, then
  `LC_ALL`/`LC_MESSAGES`/`LANG`, then English. Unsupported and Traditional
  Chinese fall back to English, not Simplified text.
- Android selection uses `AppCompatDelegate.setApplicationLocales` only; never
  `Locale.setDefault` or process-wide `updateConfiguration`. System language is
  represented by an empty locale list.

## Known issues and decisions

- Brand language (2027-01-01, static): the official product display name is
  exact `OpenI2Pd` (capital O, lowercase pen, capital I, digit 2, capital P,
  lowercase d; no space/hyphen) and is never translated or recased in current
  human-readable interfaces, dialogs/notifications/About/accessibility text,
  localized strings, store metadata, README/docs prose, new release
  notes/changelog entries and man-page prose. Never global-replace lowercase
  `openi2pd`; technical identifiers, package/repository names, paths,
  `OPENI2PD_*` variables, `dev.uhden.i2pd`, existing `OpenI2Pd` technical
  identifiers and executables (`i2pd`, `i2pd-tui`, `i2pd-mail`, `i2pd-irc`,
  `i2pdctl`, protocol tokens) keep their spelling; `open-i2pd` is a frozen
  technical token only. Historical prose/release notes/changelog entries/
  audit/provenance records/prior tags/artifacts retain original spelling.
  Keep the supplied canonical vector wordmark/logo artwork and
  `logo-original.png` unchanged (no vector-wordmark retyping in this release);
  terminal live-text marks and SVG accessible titles use `OpenI2Pd`. Translate
  human-readable icon labels, content descriptions, shortcut names,
  About/accessibility strings and store metadata in all four official locales;
  never convey a state only through an icon/colour label; accessible names
  must describe the action/state. Fastlane/store translations remain subject
  to editorial review and pending validation.

- The third string in each `tui/Commands.h` registry row is the English
  description for help, prefix suggestions, action hints and the palette.
  Keep the first two strings as fixed command IDs and aliases. Exercise
  the same label in all four locales and through both field widths.
  Search the visible label and detail independently. Keep protocol
  operands, command spellings and user text out of the translation map.

- Review base plural quantities and array lengths separately from
  locale parity. Check adjacent C++ literals in trusted TUI tables
  after changing the source extractor.

- In catalog fixtures, quote the entire expected diagnostic with
  `\Q...\E`. Single quotes inside a Perl /x pattern do not preserve
  spaces. Include a control with a space removed from the key.

- Hosts import and export prompts localize only the review labels,
  counts and confirmation hints. Preserve the a/f/u source tokens,
  wildcard and file extension, and keep ticket values and document
  paths out of translation lookups. Test an empty selection as well
  as repeated names, dropped entries and missing identities.

- The torrent discovery warning precedes import of a bare
  infohash. Keep the 32/40 ASCII digits unchanged and separate
  from translated prose. In Android the hash is a positional
  string operand, while the TUI wraps it with the notice.

- In address review preserve the `a` (aliases) and `n` (note)
  actions for both primary and alternate bindings. Keep the
  empty-to-delete warning in each locale. Notes are user text,
  with a UTF-8 byte limit independent of language or display width.

- Keep the +, * and d file selection operands in every catalog.
  Distinguish the parent subtree action from the marked-file
  count and preserve the unsigned index before the priority.

- Tracker labels hide paths and query strings before localization.
  Keep tracker slot, tier and action numerals unchanged in prompt
  translations. Zero means add for a slot and preserve for a tier.

- Local verification has two independent failure counters.
  Preserve their order (hash mismatch, operation error) across
  native detail labels and the Android torrent_check_summary
  arguments. A finished check can still have invalid pieces.

When a modal prompt displaces the status row, show the same translated
failure while editing and after submission. Use the source key directly
with `tr` in the modal renderer and pass that key to `SetStatus` after
the prompt closes. Translate the diagnostic without including rejected
input, and measure terminal columns independently of input byte limits.

For torrent batch reports, map each validated outcome token to its
own translated message. Keep the numeric ID separate. Distinguish an
unchanged state from a blocked resume or an uncertain change, even
in narrow terminal layouts.

Keep sequence and history action tokens internal. Translate history
consent, clearing and revocation as distinct actions and preserve the
affirmative keys in localized confirmation prompts.

- Page ranges refer to the current window and whole collection.
  Keep the three positional integers in Android's range and use the
  whole collection size for plural selection. TUI page help must
  distinguish list punctuation from detail brackets.

- Rate prompts describe zero as unlimited only for the two KiB/s
  operands. Keep upload slots positive in every locale. Android formats
  occupancy with two positional integers while command operands always
  use ASCII decimal digits independent of the display locale.

- For optional status flags such as `detail.swarmSeed`, check all
  three presentation paths (yes, no and unavailable). Keep the
  exact numeric wire values outside the catalogs and avoid using
  the local seeding label for full-payload verification.

- Trusted-source catalog selection pins the full File::Spec abs2rel call.
  Perltidy can add spaces inside its parentheses without changing operands.
  Update exact expected spelling while preserving path/root identity; do not
  normalize whitespace inside rendered rows, user data or quoted literals.


- Android presentation truncation uses DisplayText, shared with torrent
  rows. Exercise supplementary characters across the cutoff as well as
  BMP Chinese, null and zero limits. A UTF-16 cap is neither a byte cap nor
  a grapheme-width guarantee; protocol operands keep their own validators.

- Source harvesting selects trusted tables by repository-relative identity.
  Build that identity with File::Spec before matching it; native Windows
  separators otherwise bypass tab/help/option and terminal-error checks.
  Keep filesystem paths native for reads, cover both terminal adapters,
  and retain a rendered-data control outside the trusted-label boundary.

- The registry publishes Selection through the existing AtomicSharedPtr
  abstraction. Never instantiate atomic<shared_ptr> directly here: Android,
  OpenBSD and MinGW libc++ can lack the specialization despite C++23 mode.
  Lazy environment selection uses strong CAS so it cannot replace an explicit
  concurrent selection; shared-pointer CAS must match control-block identity.

- Locale readers retain an immutable locale/tag snapshot through lookup.
  GetLanguageTag resolves the environment on first use too. Strip POSIX
  codesets, match Chinese script subtags exactly and reject conflicting or
  unsupported scripts; explicit Hans takes precedence over its region.
  Initialize numeric locale before concurrent formatting; live language
  switches must not reset process LC_CTYPE or LC_NUMERIC.
- Native printf validation compares argument types in order, including
  length modifiers and dynamic width/precision. Consume %% atomically and
  reject %n, unsupported directives and nonportable native positional forms.
  Android positional placeholders remain the separate platform contract.
- Harvest compact tabs, static help/option prose and backend-owned errors
  alongside direct literals. Keep the literal percent shortcut outside a
  printf translation template. Reject duplicate plural keys and preserve
  separators even after Chinese or Cyrillic characters.
- The four native catalogs include English identity fallback and translated
  es/ru/zh-Hans tables; the checker prints current coverage, not a frozen
  count. Signed plural counts use safe magnitude, including INT_MIN.

- Catalog checker fixtures use raw output on every host. Native Win32
  text mode inserts CRLF into LF samples and can make escape-decoding
  regressions fail for unrelated newline policy. Keep an explicit CRLF
  negative case beside LF and escaped-key controls; do not normalize
  production catalogs to accommodate incorrectly written fixtures.
- Decode harvested C++ escapes in one left-to-right pass. Sequential global
  replacements can turn a literal backslash-plus-n into a real newline and
  merge distinct catalog keys. Keep the maintenance-checker positive pair
  and duplicate-key negative fixture together when changing this decoder.

- In variadic `FormatPrintf`, keep the zero-argument `if constexpr` branch paired
  with an `else` containing every `snprintf` call. Statements after an
  `if constexpr` without `else` are still instantiated; the empty pack then
  calls `snprintf` with a nonliteral format and no format arguments, which
  fails `-Wformat-security` under `WITH_HARDENING`. Keep a direct
  `FormatPrintf("")` instantiation in the formatting regression.

- `tr`/`ntr` are canonical `i2p::i18n` templates with global using aliases for
  historical callers. Keep both forms in `test-i18n-locale`; locale accessor
  declarations in `I18N_langs.h` include `<memory>` directly.
- Every Android `values/strings.xml` entry needs an es/ru/zh-CN translation
  (the guard rejects a missing key). Prefer reusing an existing resource over
  adding a near-duplicate; `address_book_blinded` replaced a hard-coded
  `(blinded)` in a Java row label so the marker is translatable. Titles built
  from a daemon-supplied name need no resource.

- The native catalog is a compile-time `std::map<std::string_view,
  std::string_view>` table; it is installed as code, not runtime `.mo` files.
  Do not add libintl or a runtime locale directory without a packaging and
  sandbox migration.
- `I18N.cpp` is process-local and must not depend on `ClientContext`; the TUI
  links `libi2pdlang` but not the router/client libraries.
- `TerminalUnix::Put` now treats its limit as columns; the Windows backend has
  its own cell-width implementation. Keep both semantics aligned.
- `setlocale(LC_NUMERIC, "C")` is mandatory after UI locale selection so
  progress/ratio formatting stays stable. Do not use `Locale.ENGLISH` for
  Android user-visible numbers; use the active per-app locale.
- Android locale filters and `locales_config` must stay synchronized with the
  resource directories; the compile-free guard checks key/placeholder parity.
- `I18N-003` tracks remaining standalone-tool and unknown diagnostic coverage;
  TUI help, compact labels, duration/summary templates and known engine errors
  now use the catalogs. This does not translate arbitrary remote error text.
- No compiler, CTest, Gradle, device or manual workflow has validated the
  current translations.

- New user-facing TUI/Android strings must be added in English *and* to the
  es/ru/zh-Hans catalogs. A missing native key currently falls back to the
  English source (functional but untranslated). The application-service labels
  are translated, including TUI help and `--help` descriptions. The residual
  is `I18N-003` (standalone-tool/unknown diagnostic strings). Never present an
  untranslated string as a translation or cite a closed task as the backlog.

- Native catalogs are keyed by the full English source string. C++ joins
  adjacent literals before lookup, so a multi-line `tr(...)` argument is one
  key; a translation stored against only the first fragment never matches.
  `i18n/check-i18n-catalogs.pl` harvests full arguments and verifies parity.
- The catalog checker must concatenate adjacent C++ literals in both catalog
  keys and values as well as harvested call sites; otherwise valid multi-line
  translations appear to be missing.
- `SetStatus`/`BeginPrompt` translate trusted source-array arguments; their
  composed-string overloads preserve runtime values. PutLine never guesses a
  catalog key from rendered text. Explicitly translate trusted ternary labels
  before composition. Confirmation hints must match IsAffirmative.
- Plural lookup is keyed by the English plural text and the catalogs provide
  the forms (es two, ru three, zh one). Use `ntr` for native counts and
  `<plurals>`/`getQuantityString` for Android; never concatenate a count with
  an English plural. `ntr("node", "nodes", 5)` in Russian returns `узлов`.
- Layout uses display columns (`DisplayWidth`/`wcwidth`), never byte length.
  The status/NetDb label column is 26 cells; a longer translation is truncated
  deliberately, so abbreviate before widening. Android placeholders are
  positional and `<plurals>` items must keep the same conversions.
- Android user-visible validation errors use resource ids through
  `TorrentControl.UserMessageException`; hardcoded English is a defect. The
  log row, notification channel and torrent labels carry resources. `zh-TW`/
  `zh-Hant` fall back to English and the device-only `LocaleResourceTest`
  (manual `android_ui` lane) pins that; the default JVM/Lint job does not run
  instrumentation tests.
- Machine-readable CLI output, protocol verbs, field names, config
  keys, log tokens, status wire values and hashes stay English. `autoconf_i2pd`
  uses the shared catalogs; other tools resolve the environment lazily.
  TUI --help translates prose while keeping option spellings unchanged.

- Canonical tag mapping: native/config `en`, `es`, `ru`, `zh-Hans`; Android
  resources `en`, `es`, `ru`, `zh-CN` (`values-zh-rCN`). `zh-TW`/`zh-Hant`/`zh-HK`
  fall back to **English**; never present Simplified text as Traditional.
  `docs/i18n.md` is the single policy page and must be linked from README,
  `docs/index.md` and the configuration table.
- Native plural arity differs from Android quantity categories. The locale
  checker enforces `one`/`other` for en, `one`/`many`/`other` for es,
  `one`/`few`/`many`/`other` for ru,
  and `other` only for zh-CN. Keep Chinese catalogs free of synthetic
  quantities that Android Lint reports as unused.
- English is the documentation source. Maintain docs/es/README.md,
  docs/ru/README.md and docs/zh-Hans/README.md with the English quick
  start. Keep command names, arguments and protocol keys unchanged.
  Store metadata requires separate translation review.


- A single-argument `tr()` returns `std::string_view`; binary `+` with a
  `std::string`/`const char*` operand is ill-formed in C++23. Wrap it in
  `std::string(...)` before concatenation (TUI status/footer builders do this).
  `check-i18n.cmake` rejects the unwrapped pattern in `tui/main.cpp`; a new
  rendering helper must follow the same shape.
- IRC SMP prompt `Enter to continue · Esc cancel` and TUI worker labels
  (`Platform`, `Isolation`, `Active workers`, `Core network and writes`,
  `partial`, `monolithic`, `log`, `artifacts`, `router-storage`, `signer`,
  `reseed`, `network-udp`, `network-tcp`) are present in all three translated
  native catalogs; keep source keys exact and preserve free-form `Enter`/`Esc`
  tokens. Android About QR accessibility key `identity_qr_accessibility`
  stays in all four Android catalogs. Mail Android uses `mail_reply_all`;
  IRC Android uses `irc_invited`; desktop optional clients use the active
  mail confirmation labels, `Invited`, disabled-feature notices and visible
  IRC selection/page hints in all supported catalogs.
- The December 25e continuation added four-catalog keys for Android
  address-book conflict review (`address_book_conflict_*`), Android/torrent
  creation web-seed hints/errors (`torrent_create_web_seed*`), Android
  identity visual aids (`identity_art_*`/`identity_icon_*`) and TUI
  identity-art titles/footer/help (`Visual aid only...`, `Esc close`,
  `Identity art unavailable`, `i`/`p` RandomArt help). Keep all four
  catalogs synchronized and do not translate `RandomArt`, `Identicon`,
  `SHA`, `Esc`, `i`/`p`, protocol verbs or URLs.

## Do not

- Do not translate protocol keys, IPC commands, configuration keys, log/JNI
  status tokens, bencode fields, paths, user names or torrent names.
- Do not add empty catalogs, machine-translated placeholders or Simplified
  Chinese text in a Traditional Chinese catalog.
- Do not add `Locale.setDefault`, process-wide configuration updates or a
  second locale override path.
- Do not use byte counts for TUI columns or split a UTF-8 sequence.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical
  identifiers/paths unless an approved migration exists. Inspect
  `git status`/`git diff` before editing.

## Prepare for CI

- Register a new C++ test in `tests/CMakeLists.txt`; add static catalog checks
  to `tests/check-i18n.cmake` and the compile-free labels.
- Use only static source/XML/UTF-8 inspection and read-only Git locally.
  Prepare `perl i18n/check-i18n-catalogs.pl`,
  `perl android/tools/check-android-locales.pl`,
  `cmake -P tests/check-i18n.cmake` and text/XML checks for manual CI; do not
  execute local project scripts, validators or compiler `-fsyntax-only`, nor
  run Gradle, AAPT2, Lint, CTest, a device or the full manual workflow locally.
- Keep the Android guard path in `tools/CMakeLists.txt`, `tools/tests/`,
  `tests/CMakeLists.txt` and `.github/workflows/build-android.yml` synchronized.
- Record Android translation coverage as prepared until AAPT2/Lint/device
  evidence exists.

- `i18n/check-i18n-catalogs.pl` parses adjacent C++ literals with a repeated
  capture group. Any nested `=~` match resets `$1`/`$2`, so snapshot the
  literal runs before extracting fragments; otherwise values silently become
  empty and the checker reports false missing translations.
- The Android and native catalogs are keyed by the full concatenated C++
  literal. A multi-line `tr()`/`SetStatus()`/`BeginPrompt()` argument is one
  key, never its first fragment.

## Tracking

Use `I18N-*`/`ANDROID-*` rows and the exact status vocabulary in `.agents/tracking/TODO.md`.
Record the source catalog, translated catalogs, checker result and pending
manual lanes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Locale matrix](references/locale-matrix.md)
- [Identifier boundary](references/identifier-boundary.md)
- [Android Java 25](../../../docs/android-java25.md)
- [C++23 migration](../../../docs/cpp23-migration.md)
- [Testing matrix](../../../docs/testing.md)

When converting catalog patterns to Perl extended mode, keep literal
whitespace inside the quoted-fragment character class. Capture the key and
value fragments before nested matching and review both singular and plural
parsers against the existing maintenance fixtures.

Keep interpolated printf-regex fragments noncapturing so directive, width,
precision, modifier and conversion retain their capture indices. Keep the
literal space flag inside the flag character class in extended mode.

The torrent detail add helper translates its label. Pair a shortcut
with a meaningful catalog label while keeping its session state token
unchanged. A standalone key is insufficient context for translators.

For a translated countdown, append the separator and the formatted
value independently. The TUI source contract also covers the variadic
translation overload, even though its return type owns the result.

Keep `i18n-catalog-fixtures` registered in CTest, the Perl syntax and
optional critic inventories, and the `skills-static` lane. Catalog
checker changes must update the negative fixtures and the literal
fixture loaded by `check-i18n.cmake`; do not leave a new `.t` file
discovered only by the portability scan.
