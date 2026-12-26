# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Nix package template.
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
, src ? ../..
, version ? "4.2.0"
}:

stdenv.mkDerivation {
  pname = "openi2pd";
  inherit version src;
  cmakeBuildDir = "build-nix";
  cmakeDir = "../build";

  nativeBuildInputs = [ cmake ninja perl ];
  buildInputs = [ boost openssl zlib miniupnpc ncurses ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=OFF"
    "-DWITH_BINARY=ON"
    "-DWITH_LIBRARY=OFF"
    "-DWITH_UPNP=ON"
    "-DWITH_TORRENTS=ON"
    "-DI2PD_BUILD_TUI=ON"
    "-DI2PD_TUI_REQUIRED=ON"
    "-DI2PD_BUILD_TOOLS=ON"
    "-DI2PD_INSTALL_DOCS=ON"
    "-DI2PD_INSTALL_CONFIG=OFF"
    "-DI2PD_SERVICE_MANAGER=none"
  ];

  meta = with lib; {
    description = "C++ I2P router with native TUI, BitTorrent client and tools";
    homepage = "https://github.com/daviduhden/openi2pd";
    license = licenses.bsd3;
    maintainers = [ ];
    platforms = platforms.linux;
  };
}
