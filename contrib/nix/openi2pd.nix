# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# OpenI2Pd: Nix package template.
#
# Local-source package expression. The source and version are caller
# parameters and default to this checkout and the product version in
# libi2pd/version.h. No fetch hash, fetcher call or lockfile is checked
# in; callers that use a published source archive supply their own
# verified source parameter.
#
{ lib
, stdenv
, cmake
, ninja
, perl
, boost
, openssl
, zlib
, miniupnpc
, ncurses
, withMail ? false
, withOpenpgp ? false
, withIrc ? false
, withOtr ? false
, pkg-config ? null
, gpgme ? null
, gnupg ? null
, libotr ? null
, libgcrypt ? null
, src ? lib.cleanSourceWith {
    src = ../..;
    filter = path: _type:
      !(builtins.elem (baseNameOf path) [ ".git" ".agents" "AGENTS.md" ]);
  }
, version ? "4.3.1"
}:

assert lib.assertMsg (!withOpenpgp || withMail) "withOpenpgp requires withMail";
assert lib.assertMsg (!withOtr || withIrc) "withOtr requires withIrc";
assert lib.assertMsg (!withOpenpgp || (pkg-config != null && gpgme != null && gnupg != null))
  "withOpenpgp requires pkg-config, gpgme and gnupg";
assert lib.assertMsg (!withOtr || (pkg-config != null && libotr != null && libgcrypt != null))
  "withOtr requires pkg-config, libotr and libgcrypt";

stdenv.mkDerivation {
  pname = "openi2pd";
  inherit version src;
  cmakeBuildDir = "build-nix";
  cmakeDir = "../build";

  nativeBuildInputs = [ cmake ninja perl ] ++ lib.optional (withOtr || withOpenpgp) pkg-config;
  buildInputs = [ boost openssl zlib miniupnpc ncurses ]
    ++ lib.optionals withOtr [ libotr libgcrypt ]
    ++ lib.optionals withOpenpgp [ gpgme gnupg ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=OFF"
    "-DWITH_BINARY=ON"
    "-DWITH_LIBRARY=OFF"
    "-DWITH_UPNP=ON"
    "-DWITH_TORRENTS=ON"
    "-DI2PD_BUILD_TUI=ON"
    "-DI2PD_TUI_REQUIRED=ON"
    (lib.cmakeBool "I2PD_BUILD_MAIL" withMail)
    (lib.cmakeBool "I2PD_BUILD_IRC" withIrc)
    (lib.cmakeBool "I2PD_WITH_OPENPGP" withOpenpgp)
    (lib.cmakeBool "I2PD_WITH_OTR" withOtr)
    (lib.cmakeBool "CMAKE_EXPORT_COMPILE_COMMANDS" (withIrc || withOpenpgp))
    "-DI2PD_APPLICATIONS_REQUIRED=ON"
    "-DI2PD_BUILD_TOOLS=ON"
    "-DI2PD_INSTALL_DOCS=ON"
    "-DI2PD_INSTALL_CONFIG=OFF"
    "-DI2PD_SERVICE_MANAGER=none"
  ];

  # Older caller-supplied sources may ignore unknown CMake switches.
  postInstall = lib.optionalString withMail ''
    test -x "$out/bin/i2pd-mail"
    test -f "$out/share/man/man1/i2pd-mail.1"
  '' + lib.optionalString withOpenpgp ''
    # Check the compiled provider and public-import selection
    # independently of shared library names.
    providerStatus=0
    grep -Fq 'I2PD_HAVE_OPENPGP=1' compile_commands.json || providerStatus=$?
    test "$providerStatus" = 0
    importStatus=0
    grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' compile_commands.json || importStatus=$?
    test "$importStatus" = 0
  '' + lib.optionalString withIrc ''
    test -x "$out/bin/i2pd-irc"
    test -f "$out/share/man/man1/i2pd-irc.1"
    # Check the compiled feature independently of shared library names.
    providerStatus=0
    grep -Fq 'I2PD_HAVE_OTR=1' compile_commands.json || providerStatus=$?
    test "$providerStatus" = ${if withOtr then "0" else "1"}
  '';

  meta = with lib; {
    description = "OpenI2Pd C++ I2P router with native TUI, BitTorrent client and tools";
    homepage = "https://github.com/daviduhden/openi2pd";
    license = licenses.bsd3;
    maintainers = [ ];
    platforms = platforms.linux;
  };
}
