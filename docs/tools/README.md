<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: README.

Documents project documentation.

-->

# Auxiliary tools

The tools in `../../tools/` are imported from
[PurpleI2P/i2pd-tools](https://github.com/PurpleI2P/i2pd-tools) and built
against the in-tree `libi2pd`. They are independent
executables; there is no submodule and no external i2pd checkout.

Build everything (tools are enabled by default):

```sh
cmake -S build -B build-output -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-output --parallel
```

Disable them with `-DI2PD_BUILD_TOOLS=OFF`. Executables are written to
`build-output/tools/` and installed to the configured `bindir`.

## Security

Several tools read or write private destination/router keys. Treat those files
as secrets:

- Use a private directory and do not commit key files. Native key outputs are
  created with owner-only permissions on POSIX and best-effort owner read/write
  on Windows.
- `keyinfo -p`, `x25519`, and `offlinekeys` can print or copy secret material.
- `famtool -g` writes an unencrypted EC private key PEM. Protect it and keep it
  offline.
- The key, registration and inspection tools perform no network access and
  download no code. `autoconf_i2pd` is interactive, and `i2pdctl` contacts only
  the configured I2PControl endpoint. Neither is a build step.

## Formats

Key files use the I2P destination key format (`PrivateKeys::ToBuffer`) unless a
tool documents otherwise. Base64 follows the I2P alphabet (`-~`, padding with
`=`); see [i2pbase64](i2pbase64.md). No imported tool changes the persisted
format.

## Tool index

| Tool | Purpose |
|---|---|
| [autoconf_i2pd](autoconf_i2pd.md) | Interactive configuration generator |
| [b33address](b33address.md) | Derive a b33 address from a destination |
| [b33offlinekeys](b33offlinekeys.md) | Create per-day offline keys for encrypted LeaseSets |
| [famtool](famtool.md) | Create/sign/verify router family certificates |
| [i2pbase64](i2pbase64.md) | Encode/decode I2P base64 |
| [keygen](keygen.md) | Generate a destination key pair |
| [keyinfo](keyinfo.md) | Inspect a destination key file |
| [offlinekeys](offlinekeys.md) | Create an offline signing key batch |
| [regaddr](regaddr.md) | Sign a host registration record |
| [regaddr_3ld](regaddr_3ld.md) | Sign a three-level subdomain record |
| [regaddralias](regaddralias.md) | Sign an alias/old-destination record |
| [routerinfo](routerinfo.md) | Print addresses and outbound firewall rules from RouterInfo files (iptables/ip6tables, nftables, Windows Defender, OpenBSD PF), or export an unsigned cache sample for offline review |
| [vain](vain.md) | Vanity address generator |
| [verifyhost](verifyhost.md) | Verify a host registration signature |
| [x25519](x25519.md) | Generate an X25519 key pair for encrypted LeaseSets |
| [i2pdctl](i2pdctl.md) | Perl client for I2PControl |

## Tests

CTest registers the native-tool test targets, the compile-free
`tools-inventory-static` parity check and the library-level firewall test:

- `tools-smoke`: key generation, key inspection, base64, registration and
  verification, offline keys, X25519 and CLI validation.
- `tools-regressions`: per-tool regressions beyond the smoke test, including a
  scripted non-interactive `autoconf_i2pd` transcript. It covers
  `keyinfo` with Ed25519, RedDSA and P-256 keys and every output option;
  `b33address` and `b33offlinekeys` including invalid inputs and the default
  day count; `regaddr`, `regaddr_3ld` and `regaddralias` cross-checked with
  `verifyhost`, including tamper rejection; `famtool` generation, the family
  name boundary and negative argument paths; `i2pbase64` text, UTF-8, control
  bytes, embedded NULs, whitespace, malformed input and padding that terminates
  the stream in the same or a later read; `offlinekeys` defaults, limits and
  output parseability; the atomic-writer refusal of an unwritable output path in
  `keygen`, `b33offlinekeys` and `offlinekeys`; and `vain` thread, pattern,
  signature and regex bounds. It never starts a vanity search or contacts the
  network.
- `tools-common`: host regression for shared tool helpers: bounded integer
  parsing, record-name grammar, signature-type names, secure-buffer ownership
  and same-file validation.
- `tools-hardening`: focused CLI refusals for offline-key chaining, 32-bit
  expiry overflow, output-path collisions, non-echoed operands and canonical
  signature encoding.
- `tools-inventory`: every built native artifact is present, the pinned
  upstream manifest is checked for missing files, and an unregistered
  top-level `tools/*.cpp` fails the check.
- `tools-inventory-static`: compile-free parity across the CMake target list,
  documentation navigation, Debian/RPM packaging and the manual install
  assertion.
- `tools-cli`: exact exit codes, stdout/stderr separation, `famtool` verify
  synopsis and missing family-name rejection, same-file refusal and
  CRLF-normalized registration records.
- `tools-getopt`: host regression for the MSVC getopt shim.
- `test-routerinfo-firewall`: library-level test that pins the endpoint grammar
  and renderers.

The regression test generates ephemeral keys below the build tree, restricts
them to the owner where the platform supports it, and removes the directory on
success and on failure. It uses only CMake, has a timeout per tool invocation,
and does not depend on Perl or Python.

The positive `famtool` sign/verify path needs a generated router keys file plus
a router identity, so `tools-regressions` covers only certificate generation,
the family-name boundary and the negative argument paths. `routerinfo-fixture`
(built under `BUILD_TESTING`) creates a signed RouterInfo through the
production serializer for `tools-smoke`; no binary fixture and no private key is
checked in. The `famtool` sign/verify run remains pending dynamic validation.
All workflows remain manual; dynamic validation of this test is pending the
next manual CI run. No fuzzing has been run on the imported parsers, and
dynamic Windows CLI testing also remains pending.

The Perl checks are registered separately: `perl-i2pdctl-syntax`, a
`perl-syntax-*` target for every other maintained Perl script,
`perl-portability`, `perl-maintenance-checkers`,
`perl-cpp-comment-integrity`, `perl-install-layout` and the Test::More
suites; `android-jni-symbols-static` and `i18n-static` cover the compile-free
Android/native guards. The install test verifies all declared native
executables and `LICENSE.i2pd-tools` in the `Tools` component; see
[i2pdctl](i2pdctl.md).

The maintained native tools use C++23 and the in-tree `libi2pd` library;
`autoconf_i2pd` additionally links `libi2pdlang` for its shared catalogs. `tools/common/getopt.*` provides the small getopt/getopt_long
compatibility used by MSVC while Unix keeps the system implementation.

See [provenance and inventory](provenance.md) for the pinned upstream commit,
upstream and fork-only files, licence notices and per-executable test coverage.

Registration-name failures share one typed grammar classifier across
`regaddr`, `regaddralias` and the first two `regaddr_3ld` steps. Diagnostics
identify empty names, the 255-byte bound, controls including DEL, and record
separators including backslash, without printing the rejected name. Validation
precedes private-key input. This grammar is not a DNS registration policy.
Boundary and negative CLI regressions are prepared and remain pending CI.
