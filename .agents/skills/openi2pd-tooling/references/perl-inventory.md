<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd Perl inventory.
-->
# Perl scripts and test inventory

Use with `openi2pd-tooling/SKILL.md`. This is a static map; the local
execution boundary is owned by [AGENTS.md](../../../../AGENTS.md).

## Script matrix

The source-only `tools/scripts/provision-client-auth.pl` generates
independent SAM and I2CP token sets in a private POSIX working directory.
Keep account names separate from generated secrets. Verify restrictive
modes, no overwrite and domain binding in `tools/tests/client-auth.t`
(`perl-client-auth`). Use boolean assertions for secret-derived values
so failed comparisons cannot print either operand.

| Script | Purpose | Runtime rule |
|---|---|---|
| `scripts/validate-agent-knowledge.pl`, `scripts/lib/` | Shared AK001-AK006/AKX001 worktree/range/configuration/report contract | Core Perl and argument-list Git; reads only |
| `tests/agent_knowledge_validator/test_validator.t` | Black-box validator contract with private Git fixtures | Test::More/core modules; fixture copies entry point and module tree |
| `tests/agent_knowledge_validator/test_workstreams.t` | Work package coverage and status arithmetic | Test::More and core modules. Compares `TASKS.md` with `WORKSTREAMS.md` and exercises malformed tables |
| `tests/android-javadoc-regex.t` | Extended-regex Javadoc parsing contract | Test::More/core modules; independent top-level test discovery |
| `tools/scripts/i2pdctl` | I2PControl JSON-RPC client (`exec`, `raw_info`, `info`); HTTPS-only loopback default, no TUI path | Perl core modules; `IO::Socket::SSL` or documented `openssl s_client` fallback |
| `tools/scripts/validate-branding.pl` | Branding/palette/vector/mirror checks | Perl core modules; reads assets only |
| `tools/scripts/check-doc-links.pl` | Documentation link, anchor and target checks | Perl core modules; repository-contained paths only |
| `tools/scripts/check-doc-nav.pl` | MkDocs navigation/theme/unlisted-page checks | Perl core modules; reads docs config and tree |
| `tools/scripts/check-shell-policy.pl` | Inline interpreter-source scan of Shell/Make/configuration and executable documentation fences | Core modules; source-only, not a full host-language parser |
| `tools/scripts/update-packaging-metadata.pl` | Validates/synchronizes packaging version/checksum/spec/formula/PKGBUILD/versioned `.SRCINFO`/man/i2pdctl metadata (never publishes) | Core Perl, atomic writes, validates all targets before replacing |
| `tools/tests/update-packaging-metadata.t` | Packaging metadata updater regression including Arch/Artix PKGBUILD/.SRCINFO versioned `depends`/`provides` | Test::More/core modules; private temporary trees |
| `scripts/packaging/check-packaging-inventory.pl` | Read-only packaging inventory and contract checker (Debian/RPM/Homebrew/OpenBSD/Arch/Artix/AppArmor/docs) | Core Perl; `--root` fixtures; packaging.yml/validation lanes |
| `tools/tests/packaging-inventory.t` | Negative mutation fixtures for the packaging inventory checker | Test::More/File::Temp; validation.yml skills-static and perl-quality |
| `tests/interop/hex-to-binary.pl`, `tests/interop/sam-stream-send.pl` | Named corpus conversion and bounded loopback HELLO diagnostics | Core modules; fixture inputs, explicit output limits |
| `tests/interop/sam-version-probe.pl`, `tests/interop/reports/sam-report.pl` | SAM HELLO and stream evidence conversion | Distinct loopback listeners. Keep eight ordered version replies separate from four stream pairings. |
| `tests/interop/clients/sam-stream-exchange.pl`, `tests/interop/lib/Openi2pd/InteropIsolation.pm`, `tests/interop/proxy-service-probe.pl` | Isolated byte and EOF probes | Check topology before connecting. Retain the requested port and exact response without logging data bodies or secret destinations. |
| `tests/interop/clients/snark-exchange.pl` | Mixed I2PSnark transfer and repair | Check the isolated namespace before connecting. Bind the transfer to both identities and the tunnel index. Keep stage deadlines through the final file and traffic checks. |
| `tools/tests/make-drivers.t`, `tools/tests/interop-helpers.t` | Driver argv and standalone helper regressions | Private recording fixtures; CI execution only |
| `tools/tests/fixtures/*.pl`, `tests/agent_knowledge_validator/fixtures/*.pl` | Checked-in executable doubles copied into private test directories | Paths remain data; no generated interpreter source |
| `android/tools/check-android-locales.pl` | en/es/ru/zh-CN resource parity and locale policy | Perl core modules; reads Android sources |
| `android/tools/check-android-jni-symbols.pl` | Java `native` ↔ header ↔ `Java_*` parity | Perl core modules; reads Android sources |
| `i18n/check-i18n-catalogs.pl` | native catalog key/placeholder/plural contract | Perl core modules; reads `i18n/` |
| `tools/tests/maintenance-checkers.t` | negative fixtures for link/nav/JNI checkers | Test::More/File::Temp/Open3; temporary trees only |
| `tests/daemon-recovery.pl` | Release preparation and PID recovery | Linux loopback-only namespace and CI user, private disposable state |
| `tests/interop/check-vectors.pl` | Static/differential fixture and provenance checks | Perl core modules; optional read-only Java checkout |
| `tests/interop/check-ctest-verdicts.pl` | Required interop and Unix port JUnit verdicts, including case-name summaries | Core Perl. Check the named set, rejects, skips and missing results. Never publish raw port reports. |

No CPAN, Python, Node, network install or hidden download. No script may write
outside an explicitly assigned temporary output path.

## Test names and labels

- `perl-i2pdctl-syntax`, `perl-syntax-<tool>`, `perl-i2pdctl`,
  `perl-portability`, `perl-validate-branding`, `perl-install-layout`,
  `perl-maintenance-checkers`, `perl-doc-links`, `docs-nav-static`,
  `perl-update-packaging-metadata`, `perl-packaging-inventory`,
  `android-locale-policy`,
  `android-jni-symbols-static`, `perl-agent-knowledge-contract`,
  `perl-agent-workstreams`,
  `shell-policy-static`, `perl-make-drivers`, `perl-interop-helpers`.
- Optional `perl-critic` only when `-DI2PD_PERL_CRITIC=ON` and the analyzer is
  already installed; absence is not a successful style run.
- `tools-inventory`, `tools-smoke`, `tools-regressions` and
  `test-routerinfo-firewall` cover native tools and firewall output.
- Labels: `perl`, `tools`, `docs`, `android`, `static`, `security` as
  applicable.

## CMake/CI consumers

- `tools/CMakeLists.txt` registers Perl/prove checks and installs
  `i2pdctl` plus `LICENSE.i2pd-tools`.
- `tools/test-perl-install.cmake` checks the installed script/notice layout.
- `tools/test-tools-inventory.cmake` fails on missing upstream manifests or
  unregistered top-level tool sources.
- `validation.yml` runs syntax, portability, link/nav, branding, Android policy and
  install-layout checks in the Linux lane. The same interpreter must be used
  for CMake discovery and shell/prove checks.
- `agent-skills-static` validates this reference; it does not execute Perl.
- The manual maintenance gate and manual skills lane consume the Perl validator
  contract. The portability guard scans both gates without a Python allowlist.
  Syntax/critic inventories explicitly list `.pm` files under `scripts/lib/`
  and the guard compares that list with recursive discovery; module
  files are not installed commands and need no shebang or executable mode.

## Review prompts

1. Which script/test/CMake consumer owns the changed behavior?
2. Are only core modules or already-approved runtime modules used?
3. Is the interpreter absolute/pinned consistently with CI?
4. Are paths relative to the script or repository root, and traversal/NUL
   rejected?
5. Does the change alter output consumed by docs, Android or packaging?
6. Are failures non-zero and visible, without `|| true` or skipped assertions?
