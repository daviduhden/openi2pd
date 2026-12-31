<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: dependencies.

Documents project documentation.

-->

# Dependency and minimum-version inventory

The versions below are the supported minimums for the refactored tree. They
are derived from the APIs actually used, not from upstream's historical
matrix.

| Dependency | Minimum | Why this minimum | Used by |
|---|---|---|---|
| C++ compiler | GCC 13, Clang 17, MSVC 19.35 (VS 2022 17.5) | C++23 language/library baseline (`std::jthread`, `std::span`, concepts, `std::atomic_ref`, `std::filesystem`, `std::endian`/`std::byteswap`); the portable `i2p::expected` shim remains only for the OpenBSD base libc++ gap | Everything |
| CMake | 3.24 | Modern target/usage requirements, `install(EXPORT)`, `CMakePackageConfigHelpers` and `CMAKE_TRY_COMPILE_TARGET_TYPE`; available on all supported platforms. GNUInstallDirs provides the install directories and already defines `CMAKE_INSTALL_RUNSTATEDIR` on the 3.24 floor (since 3.9); CMake installs nothing under `/run`. The optional Ninja presets use schema 5 and therefore require CMake 3.25 when `cmake --preset` is used; direct configuration keeps the 3.24 floor. | Build |
| Ninja | 1.10 | Generator for the POSIX make front-end; CMake's `Unix Makefiles` generator emits GNU make syntax | Build front-end |
| Boost | 1.74 for program_options; 1.81 with torrents | `Boost::program_options` supplies the core compiled dependency; Asio/Beast/property_tree/algorithm are header-only. Torrent RPC additionally links the compiled `Boost::json` and `Boost::url` libraries. `Boost.Container` is linked when the host ships it because a static Boost.JSON needs its out-of-line `pmr` symbols; when the producer links it, the installed package config requires the same component instead of leaving it optional. Shared builds normally resolve it transitively, while a static configure fails clearly when it is absent. The joint torrent dependency floor is 1.81; including their public headers alone does not supply implementations. The maintained Debian package enables torrents and declares all Boost build dependencies at the 1.81 floor. On CMake 3.24 with module-mode FindBoost and no BoostConfig package, the bundled header table predates Boost.URL and can emit a non-fatal `No header defined for url` warning; installations that ship BoostConfig use config mode first and silent discovery. | `libi2pd`, `libi2pd_client` |
| OpenSSL | 3.0.2 minimum; feature-probed OpenSSL 4.x (4.1.0 exercised; no dedicated 4.0.x lane) | EVP/provider/KDF/param-building APIs used by the supported code paths. OpenSSL 4.0 removed fixed TLS version methods, opaque ASN.1 strings, engine/custom-method APIs and several deprecated entry points; the tree uses `TLS_method()`/Asio role contexts, ASN.1 accessors and provider fetches. OpenSSL 4.1.0 runs through the same feature-probed path and recorded Linux/provider lanes; there is no separate 4.1-only compatibility branch. CMake reads the selected headers directly, runs compile-only feature probes and one linked modern-API probe, and caches a backend/probe stamp so a reused build directory cannot mix OpenSSL and LibreSSL answers. Ed25519ph/type 8 uses plain Ed25519; ML-KEM remains a runtime-gated 3.5+ feature. | `libi2pd`, `libi2pd_client`, daemon, tools |
| LibreSSL | 4.0 (OpenBSD 7.7+) | SHA-1/SipHash/Ed25519 APIs used by the code; the pre-4.0 in-place ChaCha20-Poly1305 workaround is gone. CMake reads `LIBRESSL_VERSION_TEXT` from the selected `opensslv.h` rather than treating the frozen compatibility version as an OpenSSL release. Feature probes select legacy EC/RSA accessors only where the provider API is absent; both `SSL_set1_dnsname` and `SSL_set1_host` are probed and a backend with neither fails configure. PQ code remains capability-gated. | OpenBSD builds |
| zlib | 1.2.11 | `inflateInit2`, raw-deflate SU3 ZIP handling; enforced by CMake | `libi2pd`, tests |
| ncursesw | 6.0 | Unix TUI and Unix terminal applications; required when `I2PD_BUILD_TUI=ON` (default) and `I2PD_TUI_REQUIRED=ON`, otherwise optional. Configuration requires the wide-character `wadd_wch` entry point; the client measures cells with locale `mbrtowc`/`wcwidth`. Windows uses the built-in Win32 console/VT backend and needs no curses library. | Unix `i2pd-tui`, `i2pd-mail`, `i2pd-irc` |
| libotr / libgcrypt | libotr 4.1.1+ in the 4.x series; libgcrypt per selected distribution/provider | Optional private IRC OTRv3 provider. Must be dynamically linked with a maintained same-toolchain/runtime build; `I2PD_WITH_OTR=OFF` leaves protected sends unavailable without plaintext fallback. | `irc/Otr.cpp` in standalone `i2pd-irc` only |
| GPGME / GnuPG engine | GPGME 2.3.1+ (or vendor-patched 1.18+ only with explicit `I2PD_GPGME_BACKPORT=ON`); GnuPG 2.2+ engine | Optional offline OpenPGP provider for desktop mail. Unix uses a forked helper; the Windows binding currently runs in the standalone mail process and requires a reviewed helper for full isolation. No package is downloaded or bundled by CMake. | `mail/GpgmeProvider.cpp` / optional provider target |
| MiniUPnPc | 2.2.6 / API 17 | Optional UPnP client; 2.2.6 is the current Ubuntu 24.04 package. API 18 adds the external-address `UPNP_GetValidIGD` signature and is selected when present; older API branches are rejected. | daemon and Android JNI when `WITH_UPNP=ON` |
| Perl | Perl 5.16+ with core modules (OpenBSD base Perl) | `i2pdctl` uses `Config`, `File::Spec`, `Getopt::Long`, `JSON::PP`, `HTTP::Tiny`, `IPC::Open3`, `IO::Select`, `POSIX` and `Symbol`; tests use `Test::More`. No CPAN or runtime download is performed. | `i2pdctl` and optional static/CI checks only |
| Git | 2.28 | The Perl validator contract creates private repositories with `git init -b`; CMake resolves Git and prepends its binary directory to that test's PATH. The OpenBSD VM installs Git explicitly. | Perl-enabled host tests; no daemon runtime dependency |
| `openssl` command | Same OpenSSL/LibreSSL base already required | Used only by the shell-free `s_client` fallback when `IO::Socket::SSL` is absent; HTTPS never downgrades to cleartext. | `i2pdctl` HTTPS fallback |

## Removed compatibility branches

| Removed | Reason |
|---|---|
| C++20 fallback in CMake and make | C++23 is a hard requirement; accepting C++20 silently removed `std::expected` |
| `-D_GLIBCXX_USE_NANOSLEEP` | GCC 4.7/4.8 workaround |
| CMake < 3.24 policy downgrade | Unsupported build environment |
| Boost < 1.55 Asio option branch | Superseded by the declared Boost 1.74 minimum |
| `#if __cplusplus >= 202002L` branches | Always true under the new standard |
| Boost.Filesystem fallback (`STD_FILESYSTEM=0`, MinGW path workaround) | C++23 `std::filesystem` is unconditional on supported toolchains |
| Boost.Atomic `shared_ptr` fallback | Project `AtomicSharedPtr` selects the standard specialization by feature macro, retaining its mutex backend for libc++ without that facility |
| `std::atomic_ref` fallback in Torrents | C++20/C++23 standard library baseline |
| `WITH_TUI` and `I2PD_BUILD_TESTS` aliases | Canonical `I2PD_BUILD_TUI` and `BUILD_TESTING` remain |
| `filelist.mk`, `Makefile.linux`, `Makefile.openbsd`, `Makefile.mingw`, GNU make syntax | Replaced by CMake and a POSIX make front-end |
| CMake < 3.21 `crypt32` workaround | Not reachable with CMake 3.24+ |
| Windows XP build path, `inet_pton_xp`/`inet_ntop_xp` and `WINVER == 0x0501` branches | C++23/MSVC 19.35 support Windows 10+; `InetPtonA`/`InetNtopA` and Network List Manager are available directly |
| `_MSC_VER` `sprintf_s` branches in SAM/Timestamp | MSVC 19.35 provides C99 `snprintf`; checked lengths now use one portable path |
| `JSON_SUPPORTED` / "Your boost version ... is too old" fallback in TorrentsRPC | CMake requires Boost 1.81 JSON/URL whenever torrents are enabled |
| `BOOST_ASIO_HAS_STD_ARRAY` and Boost.Bind placeholder workarounds | C++23 `std::array` and current Boost.Asio need no fallback |
| Android non-Clang `std::to_string`/`std::stoi` polyfill and `__ANDROID_API__ < 24` `ifaddrs.h` branch | Android minSdk is 29 (Android 10) with a Clang NDK; libc++ and `getifaddrs` are available |
| Legacy `LittleBigEndian.h`, `I2PEndian.cpp` fallback and compiler-specific byte-swap intrinsics | Windows uses C++23 `std::endian`/`std::byteswap`; Unix/Android use the platform `endian(3)` header directly |
| OpenSSL 3.0.0 SipHash exception | OpenSSL 3.0.2 is the enforced minimum |
| LibreSSL `< 4.0` in-place ChaCha20-Poly1305 copy | LibreSSL 4.0 is the enforced minimum |
| MiniUPnPc API `< 14`/`< 10`/`< 8` selection branches | MiniUPnPc 2.2.6/API 17 is the enforced minimum (API <17 is rejected); API 18 remains a signature capability check |
| Legacy LLVM atomic-builtin probe in `CheckAtomic.cmake` | C++23 `std::atomic` is unconditional; the probe was unused |
| Boost.Atomic/Boost.Filesystem entries in the OpenBSD `WANTLIB` | The tree uses `std::atomic`/`std::filesystem`; only Boost.Container/JSON/URL/ProgramOptions remain compiled dependencies |
| `EVP_MD_CTX_create`/`EVP_MD_CTX_destroy` aliases and `OPENSSL_SUPPRESS_DEPRECATED` | Replaced with `EVP_MD_CTX_new`/`EVP_MD_CTX_free`; no legacy OpenSSL alias is suppressed |
| Redundant Boost.Atomic/Filesystem CI, Debian, Docker and Android vcpkg packages | The project uses `std::atomic`, `std::filesystem` and only program_options/JSON/URL |

## Retained capability checks

These are **not** obsolete-version branches. They select between APIs that
really differ between OpenSSL and LibreSSL, or between libraries with and
without ML-KEM:

- Compile-only CMake probes in `build/CMakeLists.txt` for
  `EVP_PKEY_is_a`, `EVP_PKEY_get_group_name`, `EVP_PKEY_get_bn_param`,
  `EVP_MD_fetch`, `EVP_CIPHER_fetch`, `EVP_KDF_fetch`, `EVP_EC_gen`,
  `ASN1_STRING_get0_data`, `TLS_method`, `SSL_set1_dnsname` and
  `SSL_set1_host`. OpenSSL must provide the modern probes; LibreSSL keeps the
  small legacy fallback branches. One combined link probe references every
  selected linked capability (`EVP_EC_gen`, the chosen hostname setter and
  probed SipHash as well as provider fetches), and the cached answers are
  bound to a backend, toolchain and flag stamp. These probes never execute a
  target binary.
- `I2PD_OPENSSL_EXPECT` / `I2PD_OPENSSL_EXPECT_VERSION` are optional CI guards
  that fail configuration when the selected backend is not the intended one.
- `OPENSSL_VERSION_NUMBER` / `LIBRESSL_VERSION_NUMBER` guards remain only where
  the API genuinely differs (for example the LibreSSL ML-KEM header/API).
- `OPENSSL_PQ` for ML-KEM availability, plus the runtime `CanPublishPQ()` /
  `HighestSupportedPQVersion()` gates. A compile-time PQ build never
  advertises a parameter set that the active provider cannot create.
- `MINIUPNPC_API_VERSION >= 18` for the external-address `UPNP_GetValidIGD` signature; API 17 uses the older call plus `UPNP_GetExternalIPAddress`.
- SU3 DSA-SHA1 verification uses the selected provider's existing DSA and
  SHA-1 support and fails closed where provider policy denies them; no new
  dependency floor is introduced.
- `BOOST_ASIO_HAS_LOCAL_SOCKETS` for I2PControl's local socket.
- `__linux__`/`__OpenBSD__` guards for peer credentials, `pledge`/`unveil`,
  `IPV6_ADDR_PREFERENCES`, and platform service directories.
- The `i2p::expected` shim, `std::move_only_function` fallback and
  `__cpp_lib_chrono` fallback are retained only for the OpenBSD base libc++
  gaps; modern libc++/libstdc++/MSVC use the standard facilities.

The RPM specs require Fedora's separately packaged `boost-json` and
`boost-url` libraries through an unconditional Fedora guard
(`%if 0%{?fedora}`). Fedora 44, Fedora 45, Rawhide and later Fedora releases
therefore keep those BuildRequires instead of silently losing them at a fixed
release boundary. The maintained Fedora recipe targets Fedora 44, 45 and
Rawhide. RHEL 9 is not supported by its default GCC 11/Boost 1.75 toolchain:
it needs a separate `gcc-toolset-13` environment, and the torrent client must
be disabled with `-DWITH_TORRENTS=OFF` because Boost.URL is not available.
The specs do not claim RHEL support until that toolset path is validated.

String formatting uses `snprintf`/`vsnprintf`, `inet_ntop` and
`if_indextoname`, which are guaranteed by the declared compiler and platform
minima. The project does not depend on `strlcpy` or `strlcat`; fixed C-style
buffers use the internal `CopyString` helper instead, avoiding a libc-specific
symbol or fallback. CMake feature probes are limited to OpenSSL/LibreSSL API
selection and do not probe optional libc formatting functions. The `BOOST_ASIO_HAS_SNPRINTF` definition selects Asio's
bounded `snprintf` fallback for scope IDs; project address/endpoint formatting
avoids Asio's remaining POSIX `strcat` scope path.

No dependency is downloaded during configure, build or run. Android
dependencies continue to be provided by the existing vcpkg manifest used in CI;
the project itself has no hidden fetch step. CMake discovery relies on the
normal toolchain/prefix search path; MiniUPnPc no longer injects distribution-
specific `/usr`, `/usr/local`, `/opt/local` or source-relative paths. The
compile-free `build-system-static` test rejects download rules and hard-coded
installation paths in the maintained build files, and missing enabled
dependencies fail at configure time with a named package and, for optional
features, the matching `-DWITH_UPNP=OFF`, `-DWITH_TORRENTS=OFF` or
`-DI2PD_TUI_REQUIRED=OFF` hint.

## Linux distribution package layouts

The CMake discovery paths cover the standard package layouts used by Fedora,
Debian, Devuan, Ubuntu and Arch/Artix. The package lists below are dependency
guidance, not claims that a distribution package recipe in this tree has been
built or validated; see [Build system](build-system.md) for the install
components and options.

- **Debian, Devuan and Ubuntu:** `build-essential`, `cmake >= 3.24`,
  `ninja-build`, `libboost-program-options-dev >= 1.81`,
  `libboost-json-dev >= 1.81`, `libboost-url-dev >= 1.81`,
  `libssl-dev >= 3.0.2`, `zlib1g-dev >= 1.2.11`, `libminiupnpc-dev >= 2.2.6`,
  `libncurses-dev` (wide-character `ncursesw`) and `perl`. AppArmor packaging
  additionally uses `apparmor`/`dh-apparmor`; the maintained `debian/` package
  builds with `-DI2PD_SERVICE_MANAGER=none` and installs the profile through
  debhelper rather than `I2PD_INSTALL_APPARMOR`. Devuan packages may select
  `openrc`, `runit` or `dinit` with `-DI2PD_SERVICE_MANAGER=...` and the
  matching `I2PD_SERVICE_DIR`; the runit default `${SYSCONFDIR}/sv` resolves to
  `/etc/sv` when `SYSCONFDIR=/etc`.
- **Arch and Artix:** `base-devel`, `cmake`, `ninja`, `boost` with
  `boost-libs` (providing program_options, JSON, URL and Container), `openssl`,
  `zlib`, `miniupnpc`, `ncurses` (ncursesw) and `perl`. Arch uses the systemd
  service definition by default. Artix packages can choose `openrc`, `runit`,
  `s6`, `s6-rc` or `dinit`; pass `I2PD_SERVICE_DIR` for layouts such as
  `/etc/runit/sv` or `/etc/s6/sv`, stage `lib/sysusers.d/i2pd.conf` and
  `lib/tmpfiles.d/i2pd.conf` either directly from `contrib/` as the in-tree
  Artix recipes do or with `-DI2PD_INSTALL_SYSUSERS=ON` and/or
  `-DI2PD_INSTALL_TMPFILES=ON` without selecting systemd, and set
  `-DI2PD_S6RC_BASE_DEPENDENCY=OFF` when the s6-rc `base` bundle comes from the
  init package. `-DI2PD_INSTALL_APPARMOR=ON` installs the daemon and TUI
  profiles in the `Security` component. The split recipes include
  `hicolor-icon-theme`, `options=('!debug')`, stable prefix-map flags and
  strict namcap, package inventory and payload checks.
- **Fedora and derived systems:** see the RPM requirements and package split
  below. SELinux policy continues to be built and installed by the RPM
  subpackage, not by CMake.

The dinit definition (`contrib/dinit/i2pd`, minimum dinit 0.19 because
`restart = on-failure` requires it) installs as
`${CMAKE_INSTALL_SYSCONFDIR}/dinit.d/i2pd` when
`-DI2PD_SERVICE_MANAGER=dinit` is selected. Upstart remains an uninstalled
sample. The AppArmor option defaults to OFF and installs the maintained daemon
profile `contrib/apparmor/usr.bin.i2pd` and, when `i2pd-tui` is built, the TUI
profile `contrib/apparmor/usr.bin.i2pd-tui` under
`${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d` in the `Security` component; the
container `docker-i2pd` sample stays operator-copied. Sysusers/tmpfiles
standalone options also default to OFF so Debian's
`dh_installsysusers`/`dh_installtmpfiles` payload is not duplicated.

## Reproducibility and install paths

The top-level CMake graph contains no `string(TIMESTAMP)`/`file(TIMESTAMP)`
calls and does not force `CMAKE_PREFIX_PATH` or `CMAKE_FIND_ROOT_PATH`; callers
choose dependency mappings through the normal `CMAKE_PREFIX_PATH`,
`BOOST_ROOT`, `OPENSSL_ROOT_DIR`, `ZLIB_ROOT` or `MINIUPNPC_*` variables.
`SOURCE_DATE_EPOCH` is left to the compiler, linker and archiver toolchain;
CMake itself generates no timestamped source or install files. Windows CHM
topics are ordered deterministically, but HTML Help Workshop metadata is outside
that guarantee.

All default install destinations are relative and honor `DESTDIR`/`--prefix`,
with GNUInstallDirs variables used for bindir, libdir, includedir, sysconfdir,
datadir, mandir and docdir. GNUInstallDirs already provides
`CMAKE_INSTALL_RUNSTATEDIR` on the supported CMake 3.24 floor (since CMake
3.9), so packagers can pass `-DCMAKE_INSTALL_RUNSTATEDIR=/run` without a
project-specific fallback. No CMake install rule writes below `/run`: service
managers and maintainer scripts own `/run/i2pd`. Service definitions and the
AppArmor profile contain fixed distribution paths, so a custom prefix needs
matching service paths or `I2PD_SERVICE_DIR`. Configuring the full project is
required even for the `Service` component; init-only packages should stage
`contrib/` definitions directly.

## Packaging dependencies

Compare the recipe for your target with the [package matrix](packaging/COMPATIBILITY.md).
A dependency declaration alone cannot establish clean-chroot availability.
See [Fedora RPM
packages](packaging/FEDORA.md), [Fedora Atomic and
bootc](packaging/FEDORA-ATOMIC.md), [SELinux policy](packaging/SELINUX.md) and
[Homebrew on Linux](packaging/HOMEBREW.md) for installation details.

- **Fedora RPM (`contrib/rpm`):** BuildRequires include `gcc-c++ >= 13`,
  `cmake >= 3.24`, `ninja-build`, `zlib-devel >= 1.2.11`,
  `boost-devel >= 1.81`, the separate Fedora `boost-json` and `boost-url`
  packages under the unconditional Fedora guard, `openssl-devel >= 3.0.2`,
  `miniupnpc-devel >= 2.2.6`, `ncurses-devel`, `systemd-rpm-macros`,
  `perl-generators`, `perl-interpreter`, `git-core >= 2.28`, `checkpolicy`,
  `selinux-policy-devel`, `make`, `gawk`, `m4` and `bzip2`. The runtime
  package set declares `systemd` and `logrotate`; `i2pd-tools` requires
  `perl` and recommends `openssl` for the `i2pdctl` TLS fallback;
  `i2pd-selinux` requires `i2pd`, `selinux-policy-targeted` and
  `policycoreutils` for its policy scriptlets. The main package recommends
  `ca-certificates` and suggests `i2pd-tui`. The package split installs no
  separate libraries/devel package (internal archives only) and declares the
  account and directories through sysusers/tmpfiles rather than imperative
  account tools; the CMake-installed snippets use the `i2pd.conf` basename to
  match `%{name}.conf`. The `i2pd-selinux` subpackage supplies the optional
  SELinux policy module; a rich dependency pulls it only when
  `selinux-policy-targeted` is present, so containers and non-SELinux hosts
  do not pull it. SELinux policy remains RPM-owned; CMake does not build or
  install it, and `I2PD_INSTALL_APPARMOR` is an independent Linux AppArmor
  opt-in.
- **Static packages (`contrib/static/`):** the native Debian control
  recommends `ca-certificates` and `logrotate`; the static RPM spec
  `contrib/static/i2pd.spec` requires `logrotate` and recommends
  `ca-certificates`. These router-only packages add no optional
  mail/IRC/OpenPGP/OTR provider dependencies. Package-build and clean-host
  installation validation remains pending.
- **Linux Homebrew/Linuxbrew (`daviduhden/homebrew-openi2pd`):** The
  Linux-only formula (`depends_on :linux`) uses `cmake`, `ninja`, `boost`
  including compiled JSON/URL, `openssl@4`, `miniupnpc`, `ncurses`,
  `zlib-ng-compat` (Homebrew Linux's zlib compatibility package, also linked
  by Boost; plain `zlib` causes a linkage mismatch) and the runtime `perl`
  needed by `i2pdctl`. The formula builds the published v4.2.0 source archive
  with CMake and Ninja; that does not validate the current source tree.
  Source installation and prebuilt bottles require separate checks. The
  formula is Linux-only; macOS is available only through the opt-in
  experimental Unix source build.
- **Debian, Devuan, Ubuntu and Arch/Artix:** see the
  [distribution layouts](#linux-distribution-package-layouts) above for
  dependencies and service selection.

## OpenBSD notes

- LibreSSL is used through the same OpenSSL EVP/API surface where available.
  ML-KEM is not assumed; `PostQuantum` and NTCP2/SSU2 version selection fall
  back explicitly.
- `pledge`/`unveil` remain enabled. The new TUI socket adds only
  `rwc` access to its configured path and relies on the existing `unix` and
  `stdio` promises.
- The port integration is external to this repository. The maintained tree no
  longer requires `gmake`; `contrib/openbsd/port/` is a merge template and a
  port should invoke CMake with Ninja or the POSIX make front-end. The default
  TUI adds `devel/ncurses`/`ncursesw` to the port dependencies.

Recorded Linux, Windows and OpenBSD lanes cover OpenSSL 3.x, OpenSSL 4.1.x
and LibreSSL 4.4.x on their respective release revisions; the published
4.1.0 lanes ran the selected Homebrew `openssl@3`/`openssl@4` bottles on that
release commit. These versions are historical evidence for those revisions,
not a claim that every intermediate release was tested. OpenSSL 4.1.0 is
covered through the feature-probed OpenSSL 4.x path rather than a separate
compatibility branch. The moving OpenSSL 4.x lane does not provide a
dedicated 4.0.x regression lane, so explicit OpenSSL 4.0.x coverage remains
pending; retain that gap when changing provider APIs.
