# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# OpenI2Pd: net-vpn/openi2pd.
#
# Local Gentoo overlay ebuild template for OpenI2Pd 4.3.1. The package
# builds with CMake and Ninja, installs exactly one service definition
# through the CMake Service component (OpenRC by default, systemd when
# the USE flag is enabled), preserves the i2pd technical paths and
# identifiers, and never enables or starts the service on installation.
#
# This repository deliberately carries no Manifest, distinfo or source
# checksum for this template. Verify the published release archive and
# generate a local Manifest on a Gentoo host before merging.
#
# Maintainer: OpenI2Pd maintainers <daviduhden@users.noreply.github.com>

EAPI=8

inherit cmake

DESCRIPTION="OpenI2Pd C++ I2P router with native TUI, BitTorrent client and tools"
HOMEPAGE="https://github.com/daviduhden/openi2pd"
SRC_URI="https://github.com/daviduhden/openi2pd/releases/download/v${PV}/openi2pd-${PV}-source.tar.gz"

LICENSE="BSD-3-Clause"
SLOT="0"
KEYWORDS=""
IUSE="systemd"

BDEPEND="
	dev-build/ninja
"

RDEPEND="
	!net-vpn/i2pd
	acct-group/i2pd
	acct-user/i2pd
	dev-lang/perl
	>=dev-libs/boost-1.81
	>=dev-libs/openssl-3.0.2:0=
	>=net-libs/miniupnpc-2.2.6
	sys-libs/ncurses:0=
	sys-libs/zlib
"

DEPEND="
	>=dev-libs/boost-1.81
	>=dev-libs/openssl-3.0.2:0=
	>=net-libs/miniupnpc-2.2.6
	sys-libs/ncurses:0=
	sys-libs/zlib
"

# Select Ninja explicitly for the CMake/Ninja build contract.
CMAKE_MAKEFILES_GENERATOR=Ninja
CMAKE_USE_DIR="${S}/build"

src_configure() {
	local service_manager="openrc"
	use systemd && service_manager="systemd"
	local mycmakeargs=(
		-DCMAKE_BUILD_TYPE=Release
		-DCMAKE_INSTALL_PREFIX=/usr
		-DCMAKE_INSTALL_SYSCONFDIR=/etc
		-DCMAKE_INSTALL_LOCALSTATEDIR=/var
		-DCMAKE_INSTALL_DOCDIR=/usr/share/doc/i2pd
		-DWITH_BINARY=ON
		-DWITH_LIBRARY=OFF
		-DWITH_UPNP=ON
		-DWITH_TORRENTS=ON
		-DI2PD_BUILD_TUI=ON
		-DI2PD_BUILD_TOOLS=ON
		-DI2PD_INSTALL_DOCS=ON
		-DI2PD_INSTALL_CONFIG=ON
		"-DI2PD_SERVICE_MANAGER=${service_manager}"
		-DBUILD_TESTING=OFF
	)
	cmake_src_configure
}

src_install() {
	cmake_src_install
}
