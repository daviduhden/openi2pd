<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd tooling and firewall checklist.
-->
# Tooling, firewall and Perl checklist

Use with `SKILL.md`. This is a static map.

## Native tools

| Tool | Source | Review focus |
|---|---|---|
| `keygen`, `keyinfo`, `offlinekeys`, `b33address`, `b33offlinekeys` | `tools/*.cpp` | key formats, destination encoding, file permissions |
| `i2pbase64`, `x25519`, `verifyhost`, `famtool` | `tools/*.cpp` | encoding, length checks, output stability |
| `regaddr`, `regaddr_3ld`, `regaddralias` | `tools/*.cpp` | URL/address validation, path handling |
| `routerinfo`, `vain`, `autoconf_i2pd` | `tools/*.cpp` | untrusted RouterInfo, firewall output, option parsing |


Shared helpers: `tools/common/getopt.*`, `file.hpp`, `key.hpp`. Do not
duplicate ad-hoc parsers.

## Firewall rules

- Endpoint model in `tools/firewall.hpp`; CLI in `tools/routerinfo.cpp`.
- Backends: `iptables`, `nftables`, `windows`, `pf`; legacy `-f` output stays
  byte-compatible for IPv4, while IPv6 rules explicitly start with `ip6tables`.
- Validate address/port before rendering; deduplicate multi-file input;
  reject malformed endpoint records.
- Never execute a rule. Tests compare rendered text; no root or network.
- Preserve `--nft-family/table/chain` scoping and shell quoting of nft
  string literals. Direct calls must enforce the same family, numeric
  address, transport, port and mesh policy as the CLI. Cover both
  iptables renderers, PF label widths and IPv6 Windows display names.
- Count only selected unique endpoints toward 4096. Use a valid signed
  fixture to distinguish option refusal from a later parser failure.
  A bad later input leaves stdout empty. A failed write can be partial.

## Perl scripts

| Script | Purpose | Dependency rule |
|---|---|---|
| `tools/scripts/i2pdctl` | I2PControl JSON-RPC client (HTTPS-only, loopback default; no TUI path) | core Perl + documented runtime modules |
| `tools/scripts/validate-branding.pl` | asset/palette checks | core modules; reads only |
| `tools/scripts/check-doc-links.pl` | docs link/reference check | core modules; reads only |
| `tools/scripts/check-doc-nav.pl` | MkDocs navigation/theme/unlisted-page check (including `docs/packaging/` pages) | core modules; reads only |
| `tools/scripts/check-workflows.pl` | Manual-only trigger, permission/SHA-pin, packaging/Homebrew/metadata contract and CTest evidence guard | core modules; reads workflows/actions only |
| `tools/scripts/update-packaging-metadata.pl` | Version/source-checksum/RPM/Homebrew/OpenBSD/Arch/Artix PKGBUILD/versioned `.SRCINFO`/man/i2pdctl metadata check or atomic workspace update | core modules; validates before write; no publication |
| `scripts/packaging/check-packaging-inventory.pl` | Packaging inventory/RPM/Homebrew/Pacman/AppArmor/docs structural checker | core modules; read-only with `--root` fixtures |
| `android/tools/check-android-locales.pl` | en/es/ru/zh-CN resource parity policy | core modules; reads only |

No CPAN install, Python fallback, network fetch or hidden download. CMake
`find_package(Perl)` and CI must use the same interpreter for syntax/install
checks. See [`perl-inventory.md`](perl-inventory.md) for the script/test/CI map.

## Test map

- `tools/test-tools-inventory.cmake`: every expected tool/target.
- `tools/test-tools.cmake`, `tools/test-tools-regressions.cmake`: smoke and
  CLI behavior.
- `tools/tests/routerinfo-fixture.cpp`: BUILD_TESTING-only signed RouterInfo
  generator for positive CLI checks; never installed, and never run locally.
- `tests/test-routerinfo-firewall.cpp`: endpoint/firewall renderers.
- `tools/tests/*.t`: Perl syntax/portability/client/branding/install.
- `tools/test-perl-install.cmake`: installed layout.
- `docs-nav-static`, `perl-doc-links`, `android-locale-policy`,
  `perl-portability`, `perl-i2pdctl`, `perl-validate-branding`.
- Labels `tools`, `perl`, `security`, `docs`, `android`, `static`.

## CI notes

The Linux job builds all tools and runs inventory/smoke/regressions. The
Windows and OpenBSD jobs cover platform-specific tools. Perl syntax, `prove`,
branding, doc links and install layout run in the Linux jobs. No tool or Perl
test may be run locally by an implementation agent.
