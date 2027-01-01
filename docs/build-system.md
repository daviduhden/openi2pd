<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: build system.

Documents project documentation.

-->

# CMake and POSIX Make

For a first build, follow the [developer guide](development/README.md).
Use this reference to select targets, generators and install components.

## Configuration and API documentation

The OpenSSL capability cache binds stored answers to the exact selected
SSL/Crypto files, required compile and link inputs, compiler, target,
sysroots, runtime and per-configuration flags. A versioned length-prefixed
hash invalidates all old answers together. `build/cmake/OpenSSLProbeStamp.cmake`
is exercised by a pure prepared contract within `build-system-static`; it does
not itself compile or access libraries. Reconfigure and link with the selected
provider to exercise real libraries.

Source API documentation runs with the manual CI lanes. The `Validation`
workflow's `source-docs` job always generates the C++ API from
`docs/Doxyfile.source`; Android's `:i2pd:sourceJavadoc` task runs with the
Android lane and uses the debug compiler classpath and generated classes.
There is no `source_docs` dispatch input. The outputs are CI artifacts and do
not alter the install components. See [CI](ci.md) for workflow selection.

## Build entry points

- CMake is the single source of build rules, tests, installation and options.
- The native build and its POSIX front-end do not require GNU make. Debian's
  two Debhelper rule files retain their packaging framework's GNU dialect;
  the OpenBSD port template retains BSD ports syntax.
- The root `Makefile` uses only POSIX make syntax (`=`, variable expansion,
  explicit targets and recipes). It contains no `?=`, `wildcard`, `shell`,
  `patsubst`, `ifeq`, `ifneq`, `include` or multiline variables.
  `tests/Makefile` is a compatibility shim that forwards every target to the
  root file, so there is only one CMake configuration. Command-line overrides
  still work, for example
  `make BUILD_DIR=build-release CMAKE_FLAGS="-DCMAKE_BUILD_TYPE=Release"`.
- Make recipes delegate procedural decisions to source-controlled Shell
  drivers. `build/make-driver.sh` owns native command sequencing and guarded
  cleanup, `debian/build-driver.sh` owns package flags/parallelism, and the
  static Debian and OpenBSD port helpers own their installation manifests.
  The original phony graph remains: builds configure first, installation
  builds first, and CMake/Ninja retain incremental compilation authority.
- Platform make fragments (`Makefile.linux`, `Makefile.openbsd`,
  `Makefile.mingw`) and `filelist.mk` were removed.

## CMake layout

`build/CMakeLists.txt` remains the entry point because existing instructions
and packaging use `cmake -S build`. The project root is derived explicitly.

Targets:

- `libi2pd` — core protocol/crypto library (static by default, PIC).
- `libi2pdclient` — client protocols, links `libi2pd`.
- `libi2pdlang` — language data.
- `i2pd_privsep` — local IPC, supervisor/worker lifecycle and platform
  sandbox adapters; linked by `i2pd` and kept separate from the core library.
- `i2pd` — router daemon. Builds only when `WITH_BINARY=ON`.
- `i2pd-tui` — optional client; does not link the router libraries. Unix uses
  ncursesw, Windows uses the Win32 console/VT backend and a local named pipe.
  See [TUI on Windows](TUI-WINDOWS.md).
- `i2pd-mail` and `i2pd-irc` are optional desktop clients. Each uses
  ncursesw on Unix and the shared Win32 console/VT backend plus protected
  named-pipe route guard on Windows, and can be selected independently of
  `i2pd-tui`. `i2pd_application_support` holds the shared local socket,
  private storage, credential, console and capability adapters without
  linking router archives. The `Mail` and `Irc` components include their
  respective manual pages independently of `I2PD_INSTALL_DOCS`. See
  [mail](user-guide/mail/terminal.md), [Windows mail](user-guide/mail/windows.md),
  [OpenPGP](architecture/mail.md#optional-openpgp-provider),
  [IRC](user-guide/irc/README.md), [Windows IRC](user-guide/irc/windows.md)
  and [platform capabilities](architecture/platform-capabilities.md).
- `i2pd_jni` — Android-only shared library built when `I2PD_BUILD_JNI=ON`;
  rejected on other platforms.
- `i2pd_application_support` and `i2pd_application_ipc` — shared adapters and
  IPC support for the optional desktop clients.
- test executables from `tests/CMakeLists.txt`, registered with CTest
  (including the WIN32-only `test-tui-win32-pipe` target,
  `test-privsep-windows-ipc`, `test-application-platform` when the shared
  application support target exists, and `test-irc-tunnel` on Unix/Windows).
  Auxiliary tools are built by `tools/CMakeLists.txt` when
  `I2PD_BUILD_TOOLS=ON`; `i2pdctl` is installed as a Perl script rather than
  built as an executable.

Options:

| Option | Default | Effect |
|---|---|---|
| `WITH_LIBRARY` | ON | Install libraries and headers |
| `WITH_BINARY` | ON | Build the router |
| `I2PD_BUILD_TUI` | ON | Build `i2pd-tui` (ncursesw on Unix; Win32 backend on Windows) |
| `I2PD_TUI_REQUIRED` | ON | Fail configuration if ncursesw is missing on Unix; set OFF for an explicitly degraded build without the TUI |
| `I2PD_BUILD_MAIL` | OFF | Build `i2pd-mail` with ncursesw on Unix or the Win32 console backend on Windows. Install it with component `Mail`. |
| `I2PD_WITH_OPENPGP` | OFF | Enable GPGME 2.3.1+ for dynamic desktop mail on Linux/OpenBSD or Windows (Windows binding is in-process pending a reviewed helper). Runtime opt-in requires `--openpgp DIR`. |
| `I2PD_GPGME_BACKPORT` | OFF | Accept a vendor-maintained 1.x build from 1.18 after verifying its security patches on Unix. Do not select by version alone. |
| `I2PD_BUILD_IRC` | OFF | Build the IRC core and, on Unix with ncursesw or Windows, the `i2pd-irc` program in component `Irc`. |
| `I2PD_WITH_OTR` | OFF | Request the dynamic system libotr/libgcrypt provider for private IRC on Unix or Win32 desktop builds. |
| `I2PD_APPLICATIONS_REQUIRED` | OFF | Fail configuration if a requested desktop client or provider is unavailable. |
| `I2PD_EXPERIMENTAL_REACTOS` | OFF | Explicitly enable experimental Win32 compatibility paths for source builds targeting ReactOS; not a validated platform. |
| `I2PD_EXPERIMENTAL_FREEDOS` | OFF | Experimental FreeDOS gate; currently fails closed because the required platform/runtime/security stack is unavailable. |
| `I2PD_REMOTE_CLIENT_ONLY` | OFF | Experimental remote-client-only gate; currently fails closed until a reviewed authenticated remote gateway/client exists. |
| `I2PD_BUILD_TOOLS` | ON | Build and install the auxiliary tools |
| `I2PD_BUILD_JNI` | OFF | Android-only JNI shared library; rejected on other platforms |
| `I2PD_EXPERIMENTAL_UNIX` | OFF | Allow development-only FreeBSD, NetBSD and macOS source builds; requires `I2PD_SERVICE_MANAGER=none` and produces no release package |
| `I2PD_BUILD_WINDOWS_MANUAL` | OFF | Generate Windows HTML Help and include it in the `Documentation` install component |
| `I2PD_INSTALL_DOCS` | ON | Install the documentation tree and branding assets |
| `I2PD_INSTALL_CONFIG` | ON | Install the sample `i2pd.conf`, `subscriptions.txt` and `tunnels.conf`; set OFF when the packager ships its own examples |
| `I2PD_INSTALL_APPARMOR` | OFF | Install the maintained Linux AppArmor profiles `contrib/apparmor/usr.bin.i2pd` and, when `i2pd-tui` is built, `contrib/apparmor/usr.bin.i2pd-tui` to `${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d` in the `Security` component; rejected outside Linux. The `docker-i2pd` container sample remains operator-copied |
| `I2PD_INSTALL_SYSUSERS` | OFF | Install `contrib/sysusers.d/i2pd.conf` as `lib/sysusers.d/i2pd.conf` in the `Service` component without requiring the systemd service definition; Linux-only and off by default so Debian's debhelper-owned copy is not duplicated |
| `I2PD_INSTALL_TMPFILES` | OFF | Install `contrib/tmpfiles.d/i2pd.conf` as `lib/tmpfiles.d/i2pd.conf` in the `Service` component without requiring the systemd service definition; Linux-only and off by default for the same Debian reason |
| `I2PD_S6RC_BASE_DEPENDENCY` | ON | Install the s6-rc `dependencies.d/base` entry; set OFF when a distribution/package (for example an Artix overlay) does not provide a `base` bundle |
| `I2PD_PERL_CRITIC` | OFF | Require `BUILD_TESTING=ON`, `perlcritic` and register the `perl-critic` CTest target; configuration fails when a prerequisite is unavailable |
| `I2PD_REQUIRE_PERL` | OFF | Fail configuration instead of silently omitting the Perl-based static checks |
| `WITH_UPNP` | ON | Require MiniUPnPc 2.2.6/API 17 and define `USE_UPNP`; API 18 signature used when available; also used by the Android JNI target |
| `WITH_TORRENTS` | ON | Include the BitTorrent client and require Boost.JSON/URL; pass `-DWITH_TORRENTS=OFF` to omit it on Linux, OpenBSD or Windows |
| `WITH_STATIC` | OFF | Static link the router where supported |
| `WITH_HARDENING` | OFF | Add target-specific [compiler and linker protections](#executable-hardening). |
| `I2PD_WARNINGS_AS_ERRORS` | OFF | Opt-in `-Werror` or `/WX` through the project warning interface; imported dependency builds are unaffected, but included dependency headers can still produce diagnostics |
| `WITH_ADDRSANITIZER` | OFF | ASan |
| `WITH_THREADSANITIZER` | OFF | TSan (mutually exclusive with ASan) |
| `WITH_UNDEFSANITIZER` | OFF | UBSan |
| `WITH_LEAKSANITIZER` | OFF | Standalone LeakSanitizer, in its own dynamically linked Unix desktop build |
| `I2PD_OPENSSL_EXPECT` | empty | Optional guard that fails configure unless the selected provider is `OpenSSL` or `LibreSSL` |
| `I2PD_OPENSSL_EXPECT_VERSION` / `I2PD_OPENSSL_EXPECT_MAJOR` | empty | Optional exact-version or major-version provider guard |
| `BUILD_TESTING` | OFF | Build and register tests |
| `WITH_FUZZERS` | OFF | Build the libFuzzer targets; requires `BUILD_TESTING=ON`, Clang, ASan+UBSan and `WITH_TORRENTS=ON` |
| `I2PD_INTEROP_REFERENCE` | empty | Read-only Java comparison checkout for prepared interoperability tests (Linux, with `BUILD_TESTING=ON`) |
| `I2PD_INTEROP_IDENTITY` / `I2PD_INTEROP_HYBRID` / `I2PD_INTEROP_SU3` | OFF | Enable the identity, hybrid-transport or SU3 comparison tests; require `BUILD_TESTING=ON`, Linux and `I2PD_INTEROP_REFERENCE` |
| `I2PD_INTEROP_FIXTURE_REFERENCE` | empty | Read-only historical fixture-provenance checkout for reference-vector checks |

Sources are explicit lists. This intentionally replaces `file(GLOB ...)`:
glob results are not reliable dependency information and made installs depend
on directory contents.

Component dependencies are target-scoped:

| Component | Required dependencies | Optional dependency |
|---|---|---|
| `libi2pd` | Threads, Boost.program_options, OpenSSL/LibreSSL, zlib, libatomic when probed | Windows: `mswsock`, `ws2_32`, `iphlpapi`, `shell32`, `advapi32` (`AtomicWritePrivate` DACL) |
| `libi2pdclient` | `libi2pd`, Threads, Boost.JSON/Boost.URL when torrents are enabled | Boost.Container when the host ships it (required by a static Boost.JSON link) |
| `i2pd_privsep` | Threads; OpenBSD `util` (with an `imsgbuf_get`/`imsg_get` capability probe); Windows `advapi32`, `bcrypt`, `userenv`; shared `I2PD_HAVE_*`/`BOOST_ASIO_HAS_SNPRINTF` capability definitions | — |
| `i2pd` | `libi2pd`, `libi2pdclient`, `libi2pdlang`, `i2pd_privsep` | MiniUPnPc when `WITH_UPNP=ON` |
| `i2pd_jni` (Android) | `libi2pd`, `libi2pdclient`, `libi2pdlang`, common daemon lifecycle, UPnP, I2PControl and the shared TUI request dispatcher; no `i2pd_privsep` (`I2PD_NO_PRIVSEP`) and no AF_UNIX TUI listener | MiniUPnPc when `WITH_UPNP=ON` |
| `i2pd-tui` | Threads; Boost headers; ncursesw on Unix; Win32 libraries on Windows | — |
| `i2pd_application_support` | OpenSSL Crypto, Threads; Windows `advapi32`, `ws2_32`, `shell32` | Host platform sockets/private storage/credential adapters; never links router archives |
| `i2pd-mail` / `i2pd-irc` | shared application support, `libi2pdlang`, OpenSSL, ncursesw (Unix) or Win32 console libraries; optional GPGME/libotr targets | Selected providers disabled when absent |
| tools | in-tree libraries, Threads, portability/getopt source | — |
| tests | in-tree libraries and the `i2pd_privsep` archive | Perl/prove for syntax, portability, client and install checks; fuzzers require Clang |

No target uses a configure-time download, an in-tree glob, an absolute
installation prefix or a hidden external checkout. `WITH_STATIC` is rejected
together with sanitizer options or the Android JNI library because `-static`
cannot carry the sanitizer runtime and Android links a shared JNI object.

## Executable hardening

Configure a release build with `-DWITH_HARDENING=ON`. The settings apply
to the native targets in this build. A consumer linking the installed
archives needs its own executable policy.

| Target | Requested protections |
|---|---|
| GNU-style drivers | Strong stack protection and format diagnostics. Optimized compilations request `_FORTIFY_SOURCE` level 2 while preserving stronger distribution definitions. The C library determines coverage. |
| Linux | Immediate binding and RELRO. Probe for PIE, nonexecutable stack, stack clash protection and zero initialization. Probe for control flow protection on x86 or branch protection on AArch64. |
| OpenBSD | Keep the system compiler's native PIE and control flow defaults. Linux-specific compiler probes do not apply here. |
| FreeBSD and NetBSD development builds | Probe for PIE and nonexecutable stack in addition to immediate binding and RELRO. |
| Android | Probe for nonexecutable stack and, for `arm64-v8a`, branch protection. Preserve the NDK's shared library settings. |
| macOS development builds | Retain platform linker defaults. ELF options do not apply to Mach-O. |
| Windows | MSVC requests stack protection, SDL checks, Control Flow Guard, DEP and ASLR. On x86 and x64 it probes for CET compatibility. GNU-style drivers request dynamic base and NX. Both request high-entropy ASLR on 64-bit builds where supported. |

Check the configuration output for unavailable options. A working
compiler flag does not establish hardware or kernel enforcement. The
[CMake PIE check](https://cmake.org/cmake/help/latest/module/CheckPIESupported.html)
applies to dynamic executable links. The manual Linux jobs inspect
linked images with GNU `readelf` and reject missing protections, writable
executable segments or text relocations. They do not establish hardening
of a separately built distribution package.

When the dynamic PIE probe succeeds, `WITH_HARDENING=ON` selects
position-independent code for the project's own targets even if
`CMAKE_POSITION_INDEPENDENT_CODE` was initially off. The reduced Linux
build exercises this combination explicitly.

## Generator compatibility

CMake's `Unix Makefiles` generator produces GNU make syntax. It is therefore
not a portable generator for this project's POSIX Make objective. OpenBSD
configuration rejects that generator explicitly. The POSIX make front-end
defaults to `-G Ninja`, declares all action targets `.PHONY`, builds before
installing, and forwards `DESTDIR`/`PREFIX`:

```sh
make configure
make
make router
make tui
make tools
make test
make install
```

`make BUILD_DIR=build-release CMAKE_FLAGS="-DCMAKE_BUILD_TYPE=Release"` and
`make check` are supported; `tests/Makefile` forwards to the root `test`
target and does not keep a second build directory or option set.

Generator portability:

| Generator | Supported use |
|---|---|
| Ninja | Default for POSIX make and all maintained CI jobs; no GNU make |
| Visual Studio 17 2022 | Windows native CI; builds via CMake |
| Unix Makefiles | Rejected on OpenBSD; not used by the POSIX front-end or maintained CI. Only usable on GNU-make platforms when explicitly selected. |
| Xcode/other IDE generators | CMake may generate them, but they are outside the validated matrix |

This requires Ninja, which is a declared build dependency. It does not require
GNU make. Users may still invoke CMake directly with any generator that matches
their environment; the CMake project itself does not emit make syntax.

The Ninja presets live next to the CMake entry point in `build/`. Preset
schema 5 with `installPresets` requires CMake 3.25 or newer; the project
itself still configures with the 3.24 floor when presets are not used:

```sh
cd build
cmake --preset default
cmake --build --preset default
ctest --preset default
cmake --install --preset default
```

The `portable` preset also disables tests; `ci-linux` enables the TUI, tools
and documentation for the manual CI matrix.

Parallel build jobs are controlled with CMake, not `make -j`:

```sh
CMAKE_BUILD_PARALLEL_LEVEL=8 make
```

## Out-of-tree builds

All documented commands configure a separate build directory. In-tree builds
are not used by the Makefile and are not required.

## Installation

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc
cmake --build build-output --parallel
cmake --install build-output --prefix /usr
```

Installed files include `i2pd`, optional `i2pd-tui`, its desktop launcher,
AppStream metainfo and icons in the `Tui` component, libraries/headers (including the exported
`privsep/` headers required by the internal IPC archive) when
`WITH_LIBRARY=ON`,
configuration files under `SYSCONFDIR/i2pd`, certificates under
`DATADIR/i2pd`, the man pages matching enabled targets, CMake package files and,
when selected, a native service definition. On Windows the
runtime install places `i2pd.exe` and `i2pd-tui.exe` in `CMAKE_INSTALL_BINDIR`;
DLLs are supplied by the selected toolchain/package manager. When an RC
compiler is available, `Win32/Resource.rc2` and the client
`Win32/Resource{Tui,Mail,Irc}.rc2` scripts attach per-executable
`VERSIONINFO` (derived from `libi2pd/version.h`) and icon resources. Distinct
`Win32/openi2pd-{tui,mail,irc}.ico` binaries are pending generation; until
then the scripts and installer fall back to `Win32/openi2pd.ico` and the
`i2pd.exe` shortcut icon. PE resource and installer validation remains
manual.

### Install components

Staging can select one CMake install component at a time:

| Component | Contents |
|---|---|
| `Runtime` | `i2pd`, its `i2pd.1` manual page, configuration and certificates |
| `Tui` | `i2pd-tui`, its `i2pd-tui.1` manual page, desktop launcher, AppStream metainfo and icons; no service definition |
| `Mail` | `i2pd-mail` and `i2pd-mail.1` when the optional desktop mail client is built |
| `Irc` | `i2pd-irc` and `i2pd-irc.1` when the optional desktop IRC client is built |
| `Libraries` | `libi2pd`, `libi2pdclient`, `libi2pdlang` and the internal privilege-separation archive |
| `Development` | Public headers, the exported `privsep/` headers, `i2pd-targets.cmake`, `i2pdConfig.cmake` and the version file |
| `Tools` | Native auxiliary tools, `i2pdctl`, its manual, the shared native-tool reference and command aliases, and the renamed `LICENSE.i2pd-tools` when `I2PD_INSTALL_DOCS=OFF` (otherwise `Documentation` owns the shared licence path) |
| `Documentation` | Source `ChangeLog` installed as `changelog`, `LICENSE`, `NOTICE`, `README.md`, `LICENSE.i2pd-tools`, the filtered documentation tree (Markdown, images, CSS and SVG) and the branding assets |
| `Service` | The selected native service definition plus sysusers/tmpfiles policy (automatic for `systemd`, or explicit `I2PD_INSTALL_SYSUSERS`/`I2PD_INSTALL_TMPFILES`); requires `WITH_BINARY=ON` and `I2PD_INSTALL_CONFIG=ON` |
| `Security` | The Linux AppArmor daemon profile `usr.bin.i2pd` and, when the TUI target is built, the client profile `usr.bin.i2pd-tui`, when `I2PD_INSTALL_APPARMOR=ON`; rejected outside Linux. It does not install the container-only `docker-i2pd` sample |

Man pages are tied to the binary component rather than to
`I2PD_INSTALL_DOCS`, so a static or OpenBSD package that disables the optional
documentation tree still installs `i2pd.1`/`i2pd-tui.1`/`i2pdctl.1` and the
enabled `i2pd-mail.1`/`i2pd-irc.1` pages on Unix. Windows packages ship the
compiled manual described below. The tools
licence is installed as `LICENSE.i2pd-tools` by the `Documentation` component
when documentation is enabled, or by the `Tools` component when
`I2PD_INSTALL_DOCS=OFF`, so a component-selective install keeps the
attribution without two install rules racing for one destination. Project
documentation uses BSD-3-Clause, including files with a file-specific SPDX
declaration; no standalone CC notice file is installed.

### Windows HTML Help

The documentation-only build uses CMake, Perl, mandoc, Microsoft HTML
Help Workshop (`hhc.exe`) and 7-Zip. It obtains the version from
`libi2pd/version.h` and takes its topics from the canonical `man/` tree.
Install the tools on the build host and let CMake discover them. Use
`I2PD_MANDOC`, `I2PD_HHC` and `I2PD_7ZIP` CMake cache paths to
select explicit executables when there is more than one installation.
The manual Windows workflow provisions mandoc from Cygwin's signed
package repository and checks the SHA-256 of the Workshop archive
before extracting the compiler. The CMake target uses local tools.

```powershell
cmake -S build/windows-manual -B build-output/manual-build -G Ninja
cmake --build build-output/manual-build --target windows-manual
```

The target writes `windows-manual/openi2pd.chm` under its binary directory.
The Windows application build can generate the same file with
`-DI2PD_BUILD_WINDOWS_MANUAL=ON`. Build `windows-manual` before staging the
`Documentation` install component, which places the generated CHM in
`CMAKE_INSTALL_DOCDIR`. The option is independent of
`I2PD_INSTALL_DOCS`.

Add and edit pages under `man/` using the existing mdoc or man conventions.
Use the appropriate section in the file name and in cross-references.
The generator follows manual aliases such as `.so man1/openi2pd-tools.1`
and creates the contents, index and internal links from the same inventory.
The index includes command names, headings and option anchors. References
to unbundled system manuals remain readable as text.
Review the manual CI logs for source diagnostics, link validation and
compiled archive verification. Generated topics and their ordering are
deterministic. HTML Help Workshop can add compiler metadata to the CHM,
so identical topics alone do not establish identical CHM bytes.

The [MinGW release helper](https://github.com/daviduhden/openi2pd/blob/main/build/build_mingw.cmd) generates the manual
once and supplies it to the 32-bit ZIP, 64-bit ZIP and Inno Setup installer.
Put command-line tools in `PATH` before invoking the helper if CMake
cannot discover their installation directories. If invoking `ISCC.exe`
directly, pass the verified CHM's absolute path as `/dI2Pd_Manual` along
with the existing version definitions. Inno Setup installs and tracks the
file under the application directory, and removes it and the Start menu
shortcut during uninstall.

Use a fresh packaging checkout. The helper reads product-version.txt
from the manual build, refuses existing outputs and verifies the final
SHA256SUMS. For authorized signing use SIGN with the existing Windows
certificate store selector SIGNCERT. Never pass a password on the
command line. Verify the resulting signer against the approved identity.
Review runtime-licenses/PACKAGES in each architecture before distribution.

For the rolling RPM spec supply the same full reviewed main SHA as the
git_hash macro to both spectool and rpmbuild. The stable RPM spec targets
4.3.1 while its tracked checksum manifest still pins the published immutable
`v4.3.0` source asset during preparation; the OpenBSD port template targets
the `v4.3.1` version tag, which does not exist yet. Update checksums only from
a verified published archive.

Open **OpenI2Pd Manual** from the Start menu or open
`openi2pd.chm` from an extracted ZIP on a local drive. Windows HTML Help
supplies the viewer, contents, index and search. Windows security policies
for downloaded files and remote locations still apply.
[Microsoft HTML Help viewer](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/htmlhelp/about-the-html-help-executable-program)

For release acceptance, use a Windows 10 and a Windows 11 desktop. Open the
installed Start menu shortcut and the CHM from an extracted ZIP. Check that
the home page reports the expected version, Contents groups topics by
section, the Index resolves `i2pdctl`, and Search finds a known term such
as `proxy`. Follow a cross-reference from `i2pd(1)` to
`i2pd-tui(1)`, check that a list and a fixed-width command example display
correctly, and verify that uninstall removes the installed manual and
shortcut. The Windows CI job checks CHM members and the staged
`Documentation` install. The desktop walkthrough also covers the
installer and the viewer.

The exported package uses `configure_package_config_file`, `@PACKAGE_INIT@`
and an exact version match,
so it remains relocatable and resolves multiarch `LIBDIR`/`INCLUDEDIR` layouts.
Consumers normally install both `Libraries` and `Development`; a
Libraries-only staging tree remains discoverable with
`find_package(i2pd COMPONENTS Libraries)`.
`DESTDIR` is honoured by `cmake --install` and by the POSIX `make install`
front-end; `PREFIX` overrides the configured install prefix only for that
invocation. There is no generated `uninstall` target: use the package manager
for installed files, or remove a staged tree. Debian installs the
`Documentation`/`Tools` components with `I2PD_INSTALL_DOCS=ON` and relies on
the CMake install for README/LICENSE/NOTICE/man pages instead of duplicating
them in debhelper metadata.

### Service install selection

The `Service` component installs one native service definition for Linux. It
requires `WITH_BINARY=ON`, is independent of the library/TUI selection and can
be omitted entirely. The option is rejected
on Windows and Android, which use their own service host or JNI wrapper.

| Variable | Values | Purpose |
|---|---|---|
| `I2PD_SERVICE_MANAGER` | `none`, `systemd`, `openrc`, `runit`, `s6`, `s6-rc`, `shepherd`, `sysvinit`, `dinit` | Select the service definition to install. `none` installs nothing. Upstart remains a sample in `contrib/upstart` and is deliberately not selectable. |
| `I2PD_SERVICE_DIR` | path | Destination directory for the unit, init script or service directory. Manager-specific conventional locations are used when unset. |
| `I2PD_SERVICE_CONFDIR` | path | OpenRC `/etc/conf.d` installation directory (default `${CMAKE_INSTALL_SYSCONFDIR}/conf.d`); it is not the router configuration directory. |
| `I2PD_INSTALL_APPARMOR` | `OFF`/`ON` | Install `contrib/apparmor/usr.bin.i2pd` and, when `i2pd-tui` is built, `contrib/apparmor/usr.bin.i2pd-tui` to `${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d` in the `Security` component; Linux only. |
| `I2PD_INSTALL_SYSUSERS` | `OFF`/`ON` | Install `contrib/sysusers.d/i2pd.conf` as `lib/sysusers.d/i2pd.conf` in the `Service` component without selecting the systemd service definition; Linux only. |
| `I2PD_INSTALL_TMPFILES` | `OFF`/`ON` | Install `contrib/tmpfiles.d/i2pd.conf` as `lib/tmpfiles.d/i2pd.conf` in the `Service` component without selecting the systemd service definition; Linux only. |
| `I2PD_S6RC_BASE_DEPENDENCY` | `ON`/`OFF` | Include the s6-rc `dependencies.d/base` entry; leave OFF when the package/overlay does not provide a `base` bundle. |

The `systemd` branch installs `contrib/sysusers.d/i2pd.conf` and
`contrib/tmpfiles.d/i2pd.conf` automatically as `lib/sysusers.d/i2pd.conf`
and `lib/tmpfiles.d/i2pd.conf` (matching the `i2pd` package name and the
Debian/Fedora policy filenames). Non-systemd distributions that still want
the declarative account and directory policy can set
`I2PD_INSTALL_SYSUSERS=ON`/`I2PD_INSTALL_TMPFILES=ON`; both default to `OFF`,
are rejected outside Linux, and remain in the `Service` component. Debian
keeps `I2PD_SERVICE_MANAGER=none` and lets debhelper own its sysusers/tmpfiles
copies, so it leaves both options off. `dinit` installs the canonical
`contrib/dinit/i2pd` description unchanged as
`${CMAKE_INSTALL_SYSCONFDIR}/dinit.d/i2pd` (no `.service` suffix, matching
dinit's basename-based service names); its documented minimum is dinit 0.19
(`restart = on-failure` is supported from 0.19; 0.17 and 0.18 silently treat
it as disabled).
The s6-rc `dependencies.d/base` file is installed unless
`I2PD_S6RC_BASE_DEPENDENCY=OFF` is supplied. Linux service definitions and
the AppArmor profile use fixed distribution paths (`/usr/bin/i2pd`,
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`); with a custom prefix or
`CMAKE_INSTALL_SYSCONFDIR`, configure `I2PD_SERVICE_DIR` and the unit paths
consistently, or stage definitions directly with `DESTDIR`/package metadata.

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc \
  -DI2PD_SERVICE_MANAGER=systemd \
  -DI2PD_SERVICE_DIR=/usr/lib/systemd/system
cmake --build build-output --parallel
DESTDIR="$PWD/pkg" cmake --install build-output --component Service
DESTDIR="$PWD/pkg" cmake --install build-output
```

Install the `Service` component and the router binary into the same prefix;
installing only `Service` does not add `i2pd`. Packaging must choose exactly
one manager per package and must not install competing definitions for the same
service name. Absolute service paths do not follow `CMAKE_INSTALL_PREFIX`, so a
custom prefix requires matching `ExecStart`, data, runtime, pidfile,
configuration and log paths. Confirm the installed path from the package
manifest or `cmake --install ... --component Service --verbose` rather than
assuming a distribution's directory. The daemon defaults to foreground, the
systemd unit is `Type=exec` without `sd_notify`, and the TUI is never a
service. See [Service management](service-management.md).

Default service directories are portable baselines rather than claims about
every distribution. For example Arch/Artix runit packages commonly use
`/etc/runit/sv` and s6 packages `/etc/s6/sv`; pass
`-DI2PD_SERVICE_DIR=/etc/runit/sv` or `-DI2PD_SERVICE_DIR=/etc/s6/sv` for those
layouts while keeping the generic defaults for other distributions. The SysV
definition is a compatibility script and does not install `/etc/default/i2pd`;
a package that needs defaults must provide them. Configuration still performs
the full dependency discovery (compiler, Boost, OpenSSL/LibreSSL, zlib, optional
MiniUPnPc and ncursesw) even when only the `Service` component will be staged.
Init-only packages should install the checked-in `contrib/` files directly
instead of configuring the full native build.

### Windows TUI source selection

`I2PD_BUILD_TUI=ON` never requires Curses on Windows. The target uses
`tui/main.cpp`, `tui/TuiClientWin32.cpp`, `tui/TerminalWin32.cpp` and
`tui/TuiWin32Ipc.cpp`, and links only the Win32 libraries it uses. On Unix the
same target uses `tui/TuiClient.cpp` and `tui/TerminalUnix.cpp` with ncursesw.
Missing ncursesw is a configuration error unless `I2PD_TUI_REQUIRED=OFF` is
passed explicitly. CMake's wide-character module only accepts the `ncursesw/`
header layout, so configuration retries the plain `ncurses.h` layout and
requires a `wadd_wch` entry point; this covers OpenBSD base ncurses, which is
wide-character capable without a separate `ncursesw/` include directory. The
daemon always compiles `daemon/TuiServerCommon.cpp`; it adds
`daemon/TuiServer.cpp` only on Unix and `daemon/TuiServerWin32.cpp` plus
`tui/TuiWin32Ipc.cpp` only on Windows. See
[TUI on Windows](TUI-WINDOWS.md).

## OpenBSD ports

The OpenBSD port recipe is maintained outside this repository; the local
service/sandbox files and validation notes are in
[`contrib/openbsd/README.md`](https://github.com/daviduhden/openi2pd/blob/main/contrib/openbsd/README.md) and
[OpenBSD validation](security/openbsd-validation.md). The recipe should:

1. Build with CMake and Ninja (or run `bmake` through the POSIX front-end).
2. Use `--service` and the `/etc/i2pd` + `/var/i2pd` layout already
   documented in `contrib/openbsd`.
3. Keep the existing `pledge`/`unveil` policy; the TUI socket is covered by
   `unveil` with `rwc` on its configured path and does not require a new
   promise.
4. Not enable a terminal UI service; `i2pd-tui` is an interactive tool.
5. Configure with `-DI2PD_INSTALL_CONFIG=OFF` when the port ships its own
   examples under `share/examples` and `@sample` entries, so CMake does not
   also write an unlisted tree under `${SYSCONFDIR}/i2pd`.
6. List the compiled Boost.JSON/URL libraries (`boost_json-mt`, `boost_url-mt`)
   and `util` for imsg in `WANTLIB`. `packaging-static` checks those entries
   and that every `contrib/certificates/*.crt` file is represented in the
   PLIST.

## Packaging contracts

- Debian `rules` configures and builds with CMake/Ninja and installs via
  `cmake --install`. Obsolete Makefile patches and EOL-distribution packaging
  copies were removed. The package set separates the router/service package
  (`i2pd`) from the interactive client (`i2pd-tui`). Debian keeps
  `I2PD_SERVICE_MANAGER=none` and installs the systemd unit and SysV
  compatibility script through debhelper, avoiding duplicate service files.
  The Debian package leaves `I2PD_INSTALL_APPARMOR`,
  `I2PD_INSTALL_SYSUSERS` and `I2PD_INSTALL_TMPFILES` at their default `OFF`:
  `debian/rules` owns the profile through `dh_apparmor` and installs the
  sysusers/tmpfiles policies directly, and CMake installing second copies
  would make `dh_missing` complain. See `debian/changelog` for the package revision.
  Devuan and Ubuntu use the same CMake/Ninja Debian-format flow;
  Devuan packages can select `openrc`, `runit` or `dinit` with the matching
  `I2PD_SERVICE_MANAGER` and `I2PD_SERVICE_DIR` values. The Devuan runit
  default `${CMAKE_INSTALL_SYSCONFDIR}/sv` is already `/etc/sv` when
  `SYSCONFDIR=/etc`; Artix runit uses `/etc/runit/sv`.
- Arch/Artix package layouts use the same CMake entry point and packages
  `boost`/`boost-libs`, `openssl`, `zlib`, `miniupnpc`, `ncurses` and `perl`
  (see [Dependencies](dependencies.md)). Arch requires the TUI icon theme
  (`hicolor-icon-theme`), and the split recipes set `options=('!debug')`,
  stable prefix-map flags and strict helper checks. Artix packages can select
  `openrc`, `runit`, `s6`, `s6-rc` or `dinit`; use `I2PD_SERVICE_DIR` for
  `/etc/runit/sv`, `/etc/s6/sv` or another local service directory, set
  `I2PD_INSTALL_SYSUSERS=ON`/`I2PD_INSTALL_TMPFILES=ON` to ship the
  declarative policy without systemd, and set
  `I2PD_S6RC_BASE_DEPENDENCY=OFF` when the s6-rc `base` bundle is supplied by
  the init package rather than the router package. AppArmor is optional there
  through `I2PD_INSTALL_APPARMOR=ON` (`Security` component) or direct source
  installation. Check the [package matrix](packaging/COMPATIBILITY.md)
  for clean-chroot and platform coverage.
- Fedora RPM packaging under [`contrib/rpm`](https://github.com/daviduhden/openi2pd/tree/main/contrib/rpm) targets Fedora 44,
  Fedora 45 and Rawhide. The specs use `%autosetup` and the CMake/Ninja
  `%cmake`/`%cmake_build`/`%cmake_install` flow, build with RelWithDebInfo and
  debuginfo/debugsource, run unit-labeled `%check` tests (with a test-only
  OpenSSL config allowing SHA-1 signatures for legacy DSA fixtures on
  Fedora), and split into `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`
  and `i2pd-doc`. They
  require Fedora's separate `boost-json` and `boost-url` packages under an
  unconditional Fedora guard, not a fixed Fedora release cap. The package set
  avoids package-owned `/var` payloads and symlinks, uses declarative
  sysusers/tmpfiles and does not start the service at install time; the same
  package is designed to work for Fedora Atomic/bootc after those declarative
  fixes. See
  [Fedora RPM packages](packaging/FEDORA.md) and
  [Fedora Atomic and bootc](packaging/FEDORA-ATOMIC.md) for install context.
  RHEL 9 needs a separate `gcc-toolset-13` environment and
  `-DWITH_TORRENTS=OFF`; the current specs do not claim that toolchain path is
  validated.
- AppArmor profiles for the daemon and the TUI are maintained under
  `contrib/apparmor/`. `I2PD_INSTALL_APPARMOR=ON` installs them in the
  `Security` component under `${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d`; the
  daemon profile is always included, the TUI profile only when the TUI target
  is built, and the container-only `docker-i2pd` sample is never installed by
  CMake. Debian/Devuan/Ubuntu packages own their router/TUI copies through
  their manifests and `dh_apparmor`, so they leave the option OFF, while
  Arch/Artix packages may enable it or install the source profiles directly.
  Loading and enforcing the profiles remain pending manual CI and real-host
  validation.
- The Linux-only Homebrew tap `daviduhden/homebrew-openi2pd` builds the
  published v4.3.0 source asset with CMake/Ninja, Homebrew Boost (including
  JSON/URL), OpenSSL, MiniUPnPc, ncurses, `zlib-ng-compat` and Perl, and keeps
  configuration/state under the Homebrew prefix rather than the Cellar. It is
  not a macOS package; see [Homebrew on Linux](packaging/HOMEBREW.md).
  Historical formula validation built published release source archives on
  Linux x86_64 and ARM64; it did not build the current source tree. Bottle
  checks remain separate and require their own validation.
- The Windows helper builds with CMake/Ninja; the Windows XP path was removed.
  The build and installer sources attach per-executable resources and
  conditional optional-client shortcuts with an interim icon fallback; the
  distinct per-application ICO files remain pending generation and Windows
  validation.
- Static package metadata under `contrib/static/` stays separate from the
  maintained recipes: `contrib/static/debian/control` recommends
  `ca-certificates` and `logrotate`, and `contrib/static/i2pd.spec` requires
  `logrotate` and recommends `ca-certificates`. Neither adds optional
  mail/IRC/OpenPGP/OTR provider dependencies, and package-build validation
  remains pending.
- Build, test and package workflows use manual entry points.
  Linux native, sanitizer and fuzz jobs install the latest GCC, LLVM, CMake,
  Ninja, Boost, OpenSSL, zlib, MiniUPnPc and ncurses from Homebrew. The Debian
  package job deliberately retains the distribution toolchain so the produced
  package is validated against its declared build environment.

## Reproducibility and install paths

The CMake graph is reproducible-friendly: it does not call
`string(TIMESTAMP)`/`file(TIMESTAMP)` or embed the configure clock, and the
top-level file does not force `CMAKE_PREFIX_PATH` or `CMAKE_FIND_ROOT_PATH`.
Dependency prefixes stay caller-controlled (`CMAKE_PREFIX_PATH`, `BOOST_ROOT`,
`OPENSSL_ROOT_DIR`, `ZLIB_ROOT`, `MINIUPNPC_*`, toolchain sysroots), so
container, distro and Homebrew builds can map dependencies explicitly. The
value of `SOURCE_DATE_EPOCH` is left to the compiler/linker/archiver and
release tooling; CMake generates no timestamped source or install files.
The Windows HTML Help generator fixes topic ordering, but HTML Help Workshop
can still add metadata to the CHM, so byte-identical CHMs are not claimed.

All default install destinations are relative to `CMAKE_INSTALL_PREFIX` and
honor `DESTDIR`: GNUInstallDirs supplies `BINDIR`, `LIBDIR`, `INCLUDEDIR`,
`SYSCONFDIR`, `DATADIR`, `MANDIR` and `DOCDIR`, while the package documentation
directory is pinned to `${CMAKE_INSTALL_DATAROOTDIR}/doc/i2pd` unless the
caller overrides `CMAKE_INSTALL_DOCDIR`. GNUInstallDirs already provides
`CMAKE_INSTALL_RUNSTATEDIR` on the CMake 3.24 floor (it has existed since
CMake 3.9), so a packager override such as Debian's
`-DCMAKE_INSTALL_RUNSTATEDIR=/run` is accepted without a project-specific
fallback. CMake installs no files under `/run`: service managers and maintainer
scripts own `/run/i2pd`, and SysV/systemd service definitions are installed only
by the selected `Service` branch or by debhelper.

## Static build-system validation

`tests/check-build-system.cmake` is a compile-free CTest check. It rejects
GNU-only make syntax in the maintained front-ends, configure-time downloads
(`file(DOWNLOAD)`, `ExternalProject`, `FetchContent`), source globs, hard-coded
dependency paths in `FindMiniUPnPc.cmake`, hard-coded MSYS2/Inno paths or
`git pull` in the Windows helper, the removed OpenSSL 3.0.0/LibreSSL <4.0/XP/
MSVC-only compatibility paths, and verifies the canonical C++23/component
options, the `i2pd_privsep` component, the required POSIX Make targets and
dependency floors (OpenSSL 3.0.2, LibreSSL 4.0, MiniUPnPc 2.2.6/API 17), and
the RPM specs' CMake/Ninja macro path, unconditional Fedora Boost guard and
absence of direct make/ninja macros. It also checks the Windows
per-executable resource scripts (`Resource*.rc2`) and installer conditional
optional-client icon/shortcut macros, requiring version macros from
`libi2pd/version.h` and the interim icon fallback. It checks the
`Security`/AppArmor opt-in and destination, the `dinit` service value and
default `${CMAKE_INSTALL_SYSCONFDIR}/dinit.d` directory, the sample-only
Upstart rule, the standalone sysusers/tmpfiles options, the s6-rc
base-dependency option, the relative install destinations, the absence of a
CMake install destination under `CMAKE_INSTALL_RUNSTATEDIR`, the absence of
CMake build timestamps and forced dependency prefixes, and the synchronized
documentation markers. It
scans first-party C++ sources for
unbounded
`sprintf`/`strcat`/`strcpy`/`strncpy`-family calls and requires the bounded
`BOOST_ASIO_HAS_SNPRINTF=1` selection. It is registered as
`build-system-static` and is part of the manual CI suite.
`tests/check-services.cmake` separately checks the foreground/service-manager
contract, forbidden readiness claims, ownership and log-directory wiring, and
is registered as `services-static`.

## Verify an installation

Use [component installation](#install-components) to stage files into a
clean directory. Configure an independent consumer against that prefix.
Check that the imported libraries select the same SSL provider, compiled
Boost components and platform definitions as the producer. On Windows,
check the icon and product version in the resulting executable as well as
the availability of the resource compiler.

Consult the [validation matrix](maintainers/continuous-integration.md) for platform scope
and the [regression guide](testing.md) for failure diagnosis.
Package installation, service startup and enforcing sandbox checks each
require their own evidence. See [testing](testing.md) and
[service management](service-management.md).
