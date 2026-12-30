#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Debian build command driver.
#
# Debhelper invokes ACTION from the source root. dpkg-buildflags observes
# the maintainer hardening and reproducibility variables exported by
# debian/rules. Each flag string is one CMake definition; no eval or
# secondary word splitting is permitted. DEB_BUILD_OPTIONS selects at
# most one parallel count, maps noopt to the Debug build type and appends
# -O0 after all dpkg-buildflags values (preserving hardening flags) so
# RelWithDebInfo's -O2 is not applied, and accepts nodoc as a no-op
# because the packaged documentation is static source text required by
# the package manifests.
# An explicit SOURCE_DATE_EPOCH is preserved for
# CMake and the compilers; when it is absent, derive it from the latest
# changelog entry when dpkg-parsechangelog is available instead of using
# wall-clock time. Installation receives the absolute source root as its
# second argument. This helper downloads nothing and performs only the
# requested phase.

set -eu
set -f

if [ "$#" -lt 1 ]; then
	printf '%s\n' 'usage: build-driver.sh configure|build|clean|install|openpgp-depends [SOURCE_ROOT]' >&2
	exit 2
fi

if [ -z "${SOURCE_DATE_EPOCH:-}" ] && command -v dpkg-parsechangelog >/dev/null 2>&1; then
	source_date_epoch=$(dpkg-parsechangelog -S Timestamp 2>/dev/null || true)
	if [ -n "$source_date_epoch" ]; then
		SOURCE_DATE_EPOCH=$source_date_epoch
		export SOURCE_DATE_EPOCH
	fi
fi
if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then
	case "$SOURCE_DATE_EPOCH" in
	*[!0-9]*)
		printf '%s\n' 'invalid SOURCE_DATE_EPOCH (expected decimal seconds)' >&2
		exit 2
		;;
	esac
	export SOURCE_DATE_EPOCH
fi

# The upstream version in gpgme.pc does not identify the security
# revision. Match Debian's development and runtime packages before
# enabling the 1.x backport and again when generating dependencies.
reject_openpgp() {
	printf 'Debian OpenPGP profile: %s\n' "$1" >&2
	exit 2
}

select_openpgp() {
	arch=$(dpkg-architecture -qDEB_HOST_ARCH)
	case "$arch" in
	amd64|arm64) ;;
	*) reject_openpgp 'requires amd64 or arm64' ;;
	esac
	development=$(dpkg-query -W -f='${db:Status-Status} ${Version}' "libgpgme-dev:$arch")
	version=${development#installed }
	[ "$development" = "installed $version" ] || reject_openpgp 'missing GPGME development package'
	case "$version" in
	1.*)
		# DSA-6646-1 applies to the trixie security package only.
		if ! dpkg-vendor --is Debian ||
			! printf '%s\n' "$version" | grep -Eq '^1\.24\.2-3\+deb13u[1-9][0-9]*(\+b[1-9][0-9]*)?$'; then
			reject_openpgp 'unverified GPGME 1.x security revision'
		fi
		runtime=libgpgme11t64
		minimum=1.24.2-3+deb13u1
		gpgme_backport=ON
		;;
	2.*)
		runtime=libgpgme45
		minimum=2.3.1-1
		gpgme_backport=OFF
		;;
	*) reject_openpgp 'unsupported GPGME series' ;;
	esac
	dpkg --compare-versions "$version" ge "$minimum" ||
		reject_openpgp 'GPGME security update required'
	installed=$(dpkg-query -W -f='${db:Status-Status} ${Version}' "$runtime:$arch")
	[ "$installed" = "installed $version" ] ||
		reject_openpgp 'GPGME runtime and development packages must match'
	multiarch=$(dpkg-architecture -qDEB_HOST_MULTIARCH)
	export PKG_CONFIG_PATH='' PKG_CONFIG_LIBDIR="/usr/lib/$multiarch/pkgconfig:/usr/share/pkgconfig"
	pc_version=$(pkgconf --modversion gpgme) ||
		reject_openpgp 'cannot read GPGME pkg-config version'
	[ "$pc_version" = "${version%-*}" ] ||
		reject_openpgp 'unexpected GPGME pkg-config version'
}

case "$1" in
configure)
	# Keep these profile names aligned with debian/control. Pass OFF
	# explicitly too, so a reused CMake cache cannot select a client
	# or provider omitted from the requested binary package set.
	build_mail=OFF
	with_openpgp=OFF
	gpgme_backport=OFF
	build_irc=OFF
	with_otr=OFF
	for profile in ${DEB_BUILD_PROFILES-}; do
		case "$profile" in
		pkg.i2pd.mail) build_mail=ON ;;
		pkg.i2pd.openpgp) with_openpgp=ON ;;
		pkg.i2pd.irc) build_irc=ON ;;
		pkg.i2pd.otr) with_otr=ON ;;
		esac
	done
	if [ "$with_otr" = ON ] && [ "$build_irc" != ON ]; then
		printf '%s\n' 'pkg.i2pd.otr requires pkg.i2pd.irc' >&2
		exit 2
	fi
	set --
	if [ "$with_openpgp" = ON ]; then
		[ "$build_mail" = ON ] || reject_openpgp 'pkg.i2pd.openpgp requires pkg.i2pd.mail'
		select_openpgp
		# Discard cached provider paths when changing package sets.
		set -- --fresh -DPKG_CONFIG_EXECUTABLE=/usr/bin/pkgconf -DPKG_CONFIG_USE_CMAKE_PREFIX_PATH=OFF
	fi
	c_flags=$(dpkg-buildflags --get CFLAGS)
	cpp_flags=$(dpkg-buildflags --get CPPFLAGS)
	cxx_flags=$(dpkg-buildflags --get CXXFLAGS)
	link_flags=$(dpkg-buildflags --get LDFLAGS)
	build_type=RelWithDebInfo
	for option in ${DEB_BUILD_OPTIONS-}; do
		case "$option" in
		noopt)
			# Keep every dpkg-buildflags value (including hardening)
			# and append -O0 after them; Debug adds only -g, so no
			# later -O2 from RelWithDebInfo can override it.
			build_type=Debug
			c_flags="$c_flags -O0"
			cxx_flags="$cxx_flags -O0"
			;;
		nodoc)
			# Documentation is static source text and is required
			# by debian/i2pd.install; there is no doc build step to
			# skip.
			;;
		esac
	done
	cmake -S build -B build-debian -G Ninja "$@" \
		"-DCMAKE_BUILD_TYPE=$build_type" \
		-DCMAKE_INSTALL_PREFIX=/usr \
		-DCMAKE_INSTALL_SYSCONFDIR=/etc \
		-DCMAKE_INSTALL_LOCALSTATEDIR=/var \
		-DCMAKE_INSTALL_RUNSTATEDIR=/run \
		-DI2PD_BUILD_TUI=ON -DI2PD_BUILD_TOOLS=ON \
		"-DI2PD_BUILD_MAIL=$build_mail" "-DI2PD_BUILD_IRC=$build_irc" \
		"-DI2PD_WITH_OPENPGP=$with_openpgp" "-DI2PD_GPGME_BACKPORT=$gpgme_backport" \
		"-DI2PD_WITH_OTR=$with_otr" -DI2PD_APPLICATIONS_REQUIRED=ON \
		-DWITH_LIBRARY=OFF \
		"-DCMAKE_C_FLAGS=$c_flags $cpp_flags" \
		"-DCMAKE_CXX_FLAGS=$cxx_flags $cpp_flags" \
		"-DCMAKE_EXE_LINKER_FLAGS=$link_flags" \
		"-DCMAKE_SHARED_LINKER_FLAGS=$link_flags" \
		"-DCMAKE_MODULE_LINKER_FLAGS=$link_flags" \
		-DBUILD_TESTING=OFF -DI2PD_INSTALL_DOCS=ON \
		-DI2PD_INSTALL_CONFIG=ON -DI2PD_OPENSSL_EXPECT=OpenSSL \
		-DI2PD_SERVICE_MANAGER=none
	;;
build)
	jobs=
	seen_parallel=false
	for option in ${DEB_BUILD_OPTIONS-}; do
		case "$option" in
		parallel=*)
			if [ "$seen_parallel" = true ]; then
				printf '%s\n' 'multiple parallel counts in DEB_BUILD_OPTIONS' >&2
				exit 2
			fi
			seen_parallel=true
			jobs=${option#parallel=}
			case "$jobs" in
			*[!0-9]*)
				printf '%s\n' 'invalid parallel count in DEB_BUILD_OPTIONS' >&2
				exit 2
				;;
			esac
			if [ -n "$jobs" ]; then
				case "$jobs" in
				*[1-9]*) ;;
				*)
					printf '%s\n' 'parallel count must be positive' >&2
					exit 2
					;;
				esac
			fi
			;;
		esac
	done
	if [ -n "$jobs" ]; then
		cmake --build build-debian --parallel "$jobs"
	else
		cmake --build build-debian --parallel
	fi
	;;
clean)
	cmake -E remove_directory build-debian
	;;
install)
	if [ "$#" -ne 2 ] || [ -z "$2" ]; then
		printf '%s\n' 'install requires the source root' >&2
		exit 2
	fi
	DESTDIR=$2/debian/tmp cmake --install build-debian
	;;
openpgp-depends)
	# Symbol versions alone can allow the unpatched library. Keep
	# shlibs:Depends and add a floor for the ABI actually linked.
	select_openpgp
	substvars=debian/i2pd-mail-openpgp.substvars
	# Require exactly one direct, native GPGME dependency. A matching
	# substring in an alternative, a second ABI or a stale substitution
	# cannot establish which security revision the binary needs.
	floor="$runtime (>= $minimum)"
	existing=$(awk -v runtime="$runtime" -v arch="$arch" -v floor="$floor" '
		/^shlibs:Depends[!?]?=/ {
			++records
			sub(/^shlibs:Depends[!?]?=/, "")
			count = split($0, deps, ",")
			for (i = 1; i <= count; ++i) {
				if (deps[i] !~ /libgpgme/) continue
				++providers
				gsub(/^[[:space:]]+|[[:space:]]+$/, "", deps[i])
				sub(/[[:space:]]+\(>= [^()[:space:]]+\)$/, "", deps[i])
				if (deps[i] != runtime && deps[i] != runtime ":" arch) invalid = 1
			}
		}
		/^openpgp:Depends[!?]?=/ {
			++floors
			if ($0 != "openpgp:Depends=" floor) invalid = 1
		}
		END {
			if (invalid || records != 1 || providers != 1 || floors > 1) exit 1
			print floors + 0
		}
	' "$substvars") ||
		reject_openpgp 'missing or unexpected GPGME runtime dependency'
	if [ "$existing" = 0 ]; then
		printf 'openpgp:Depends=%s (>= %s)\n' "$runtime" "$minimum" >>"$substvars"
	fi
	;;
*)
	printf 'unknown Debian build action: %s\n' "$1" >&2
	exit 2
	;;
esac
