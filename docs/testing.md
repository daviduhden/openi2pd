<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Testing a change

Follow the [build guide](development/README.md) with `BUILD_TESTING=ON`. From
the repository root, list available tests before selecting a subset.

```sh
ctest --test-dir out/native -N
ctest --test-dir out/native --output-on-failure --no-tests=error --output-junit results.xml
```

Use the matching configuration with a multi-configuration generator, for
example `ctest --test-dir build-msvc -C Release`. Native tests have a
120-second default timeout per test (300 seconds in sanitizer builds).
`OPENI2PD_TEST_LOG_LEVEL` controls diagnostic output for native tests
(`none`, `critical`, `error`, `warn`, `info` or `debug`; `warning` is accepted
as an alias; default `info`). Remove identities, tokens and local paths from
reports.

## Choose a group

CTest labels group registered tests. Select one group at a time while
iterating, then run the full suite for integration:

```sh
ctest --test-dir out/native -L unit --output-on-failure
ctest --test-dir out/native -L interop --output-on-failure
ctest --test-dir out/native -L static --output-on-failure
```

Labels include `unit`, `integration`, `platform`, `ipc`, `security`,
`memory`, `tui`, `torrent`, `interop`, `static`, `docs`, `perl`, `packaging`,
`services`, `android` and `ci`. A test absent from `-N` was excluded at
configure time because its platform, dependency, sanitizer or external
reference was not available; check the configure summary before interpreting
an empty result. Compile-free checks such as `build-system-static`,
`services-static`, `language-modernization-static` and `interop-static` verify
source contracts and fixtures without building the corresponding target
behavior. Branding, navigation and agent-knowledge checks are also
compile-free: `validate-branding.pl`, `check-doc-links.pl`,
`check-doc-nav.pl` and `agent-skills-static` inspect files, links, palette
literals and skill structure only.

## Branding, design and documentation checks

The branding validator is a static, read-only check. Its exact coverage is
defined by `tools/scripts/validate-branding.pl`; it verifies the expanded asset
inventory and recursive docs mirror equality, SVG vector/security constraints
and canonical fills, documented byte-identical aliases, pinned PNG/ICO
dimensions and the supplied `logo-original.png` digest, palette/design-token
JSON and CSS exports/literals, canonical palette literals in platform files and
the localized desktop/Windows launcher strings. It does not render assets,
inspect raster pixels or prove Android, TUI, desktop, MkDocs, store or
social-preview rendering. The
[asset inventory](branding/assets.md#static-validation) and
[brand guidelines](design/BRAND-GUIDELINES.md) record the source and pending
visual checks.

Documentation checks include:

```sh
perl tools/scripts/check-doc-links.pl docs
perl tools/scripts/check-doc-nav.pl
perl tools/scripts/validate-branding.pl
```

These commands are for authorized human/manual CI runs; repository agents
under the static-only policy inspect files and prepare tests without running
them locally. Markdown links, anchors, `docs/mkdocs.yml` navigation, the
light-on-dark sidebar logo, the `docs/assets/branding/` mirror (including
`guidelines/`) and the `docs/design/` pages must be reviewed together when
design content changes. Visual/device validation still needs manual checks
for docs light/dark themes, Android adaptive/monochrome icons and themes,
TUI monochrome/contrast/8/16/256/truecolor modes, Windows shortcuts/installer
icons, packaging desktop icons and the social-preview upload.

## Sanitizers

Use a fresh build directory per sanitizer. Configure with `BUILD_TESTING=ON`
and `WITH_STATIC=OFF`. Rebuild the affected libraries as well as tests.

| Purpose | Enable |
|---|---|
| Memory errors | `WITH_ADDRSANITIZER` |
| Undefined behavior | `WITH_UNDEFSANITIZER` |
| Combined checks and fuzzing | `WITH_ADDRSANITIZER` and `WITH_UNDEFSANITIZER` |
| Data races | `WITH_THREADSANITIZER` |
| Leaks in isolation | `WITH_LEAKSANITIZER` |

The [standalone LeakSanitizer runtime](https://clang.llvm.org/docs/LeakSanitizer.html)
links without address instrumentation. It requires its own dynamic Unix
desktop build and a successful runtime link probe. The ASan jobs also enable
leak detection where available. Keep each result with its exact configuration.
Avoid using sanitizer builds for production traffic.

Record the first failure, platform, compiler, provider and revision. A
skipped platform fixture leaves the behavior unverified.

## Interoperability and mixed-network checks

For [interoperability](interoperability/test-matrix.md), use isolated routers,
fresh identities and synthetic data. Establish same-implementation controls,
swap peer roles, check actual data and repeat after restart. Keep fixture
provenance separate from the Java version under test.

Configure the read-only Java comparison checkout with
`-DI2PD_INTEROP_REFERENCE=/path/to/i2p.i2p` and enable the relevant checks
(`I2PD_INTEROP_HYBRID`, `I2PD_INTEROP_IDENTITY`, `I2PD_INTEROP_SU3`). Use
`-DI2PD_INTEROP_FIXTURE_REFERENCE` for the historical fixture corpus. The
[validation guide](interoperability/validation.md) explains which results
belong to the current source and which are historical release evidence.

## Fuzz targets

Use Clang with `WITH_FUZZERS=ON`, `BUILD_TESTING=ON`, `WITH_ADDRSANITIZER=ON`,
`WITH_UNDEFSANITIZER=ON` and `WITH_TORRENTS=ON`. Select the matching corpus under
`tests/fuzz/corpus/`. See [CI](ci.md) for bounded smoke runs.

- `fuzz-tui-protocol` — request/response parser, field encoder, framing.
- `fuzz-http-parser` — request/response parser, URL decoder, chunk merger and tunnel header transformer.
- `fuzz-protocol-bounds` — IdentityEx, LeaseSet, I2NP and RouterInfo parsers.
- `fuzz-log-record` — bounded/sanitized log record snapshot.
- `fuzz-privsep-protocol` — worker frame, log/config payload and network-batch decoders.
- `fuzz-torrents-parsers` — bencode, metainfo, peer block, DHT node parsers.
- `fuzz-torrents-krpc` — KRPC envelope, token and error decoders.
- `fuzz-torrents-extensions` — PEX and BEP 10 extension payloads.
- `fuzz-i2np-policy` — I2NP dispatch predicates, expiry and clove allowlists.
- `fuzz-ntcp2-blocks` — SessionConfirmed block ordering and handshake padding tables.
- `fuzz-sam-control` — SAM HELLO/parameter/frame parsers.
- `fuzz-i2cp-message` — I2CP SEND MESSAGE wire parser.
- `fuzz-i2np-database` — DatabaseSearchReply body parser.
- `fuzz-base-blinding` — Base32/Base64 decoders and strict b33 parsing.
- `fuzz-signature-der` — ECDSA P-521 DER sizing and verification with a fixed identity.

## Perl and script checks

When Perl is available, the build registers syntax, portability, client and
maintenance checks. `-DI2PD_REQUIRE_PERL=ON` turns missing Perl into a
configure error, and `-DI2PD_PERL_CRITIC=ON` adds the optional Perl::Critic
check (requires `BUILD_TESTING=ON` and `perlcritic`). See
[maintaining the Perl tools](development/perl-migration.md) for direct
commands.

Android unit, lint, JNI and instrumentation verification is described in
[Java 25 on Android](android-java25.md#verification-stages) and the
[Android build guide](devs/building/android.md).
