<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: requirements.

Documents project documentation.

-->

# Build requirements

OpenI2Pd supports Linux, OpenBSD, Windows 10+ and Android 10+ as release
targets. FreeBSD, NetBSD and macOS have an opt-in development build enabled
with `-DI2PD_EXPERIMENTAL_UNIX=ON` and `-DI2PD_SERVICE_MANAGER=none`; they
have no release package and are not validated release platforms. Solaris and
other unlisted systems are rejected by the top-level CMake entry point. Use
upstream i2pd for unsupported platforms. See the
[platform summary](../../compatibility/supported-platforms.md).

OpenI2Pd requires:

* A C++23 compiler: GCC 13+, Clang 17+, or MSVC 19.35 (VS 2022 17.5)+. See
  [C++23 migration](../../cpp23-migration.md) for the language rationale and
  ownership limits.
* CMake 3.24 or newer (3.25+ for the optional presets in `build/`).
* Ninja 1.10 or newer for the POSIX make front-end and maintained manifests.
  CMake can also be invoked directly with a generator supported by the local
  toolchain, except that OpenBSD rejects `Unix Makefiles`.
* Boost 1.74+ with `program_options`. Boost 1.81+ with `json` and `url` is
  required when the torrent client is enabled (the default outside Android).
* OpenSSL 3.0.2+ or LibreSSL 4.0+.
* zlib 1.2.11+.

Optional:

* MiniUPnPc 2.2.6+ (API 17) when `WITH_UPNP=ON` (default ON; API 18 is used
  when available for the external-address form). Pass `-DWITH_UPNP=OFF` to
  omit UPnP where no suitable library is available. The Android JNI build
  also links MiniUPnPc because UPnP is enabled by default in the app.
* ncursesw 6.0+ for `i2pd-tui` on Unix (`I2PD_BUILD_TUI=ON` and
  `I2PD_TUI_REQUIRED=ON` by default; set either OFF for a TUI-less build).
  Windows uses the Win32 console/VT backend and needs no Curses library; see
  [TUI on Windows](../../TUI-WINDOWS.md).
* Optional desktop clients: `I2PD_BUILD_MAIL=ON` and/or
  `I2PD_BUILD_IRC=ON`; GPGME 2.3.1+ for OpenPGP mail (`I2PD_WITH_OPENPGP=ON`)
  and libotr/libotr/libgcrypt for IRC OTR (`I2PD_WITH_OTR=ON`) on supported
  desktop platforms. See [platform capabilities](../../architecture/platform-capabilities.md).
* Perl 5.16+ with core modules for the optional static checks, `i2pdctl` and
  the Test::More/TAP suites; `prove` is used when present and the TAP files
  run directly otherwise. `perlcritic` is optional and never downloaded.
  Without Perl, `BUILD_TESTING` still builds the native tests but skips the
  Perl guards; see [Perl tools](../../development/perl-migration.md).

The POSIX make front-end uses Ninja because CMake's `Unix Makefiles` generator
emits GNU make syntax. GNU make is not required by the CMake build or the POSIX
front-end. Debian's `debian/rules` is packaging glue executed by debhelper; it
is not part of the project build graph.

See [dependencies](../../dependencies.md) for the detailed rationale and the
list of removed compatibility branches, and
[CMake and POSIX Make](../../build-system.md) for the target, option, install
and test model. No GNU make, submodule or download-at-configure step is
supported.
