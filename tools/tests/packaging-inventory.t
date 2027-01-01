#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: packaging inventory checker regressions.
#
# Test::More fixtures for scripts/packaging/check-packaging-inventory.pl.
# Every fixture lives in a private File::Temp tree; the checker is invoked
# with the current Perl interpreter and no compiler, package manager,
# network or repository mutation is performed.
#

use 5.016;
use strict;
use warnings;

use Carp           qw(croak);
use Errno          qw(EINTR);
use File::Basename qw(basename dirname);
use File::Path     qw(make_path);
use File::Spec;
use File::Temp qw(tempdir tempfile);
use FindBin    qw($Bin);
use IPC::Open3 qw(open3);
use Test::More;

my $script = File::Spec->rel2abs(
    File::Spec->catfile(
        $Bin,              File::Spec->updir,
        File::Spec->updir, 'scripts',
        'packaging',       'check-packaging-inventory.pl'
    )
);
my $temporary      = tempdir( CLEANUP => 1 );
my $SAMPLE_VERSION = '1.2.3';
my $SAMPLE_SHA     = '0123456789abcdef' x 4;
my $NEW_SHA        = 'fedcba9876543210' x 4;

sub write_file {
    my ( $root, $relative, $contents ) = @_;
    my $path = File::Spec->catfile( $root, split m{/}x, $relative );
    make_path( dirname($path) );
    open my $handle, '>:raw', $path or die "open $path: $!\n";
    print {$handle} $contents or die "write $path: $!\n";
    close $handle             or die "close $path: $!\n";
    return;
}

sub read_file {
    my ($path) = @_;
    open my $handle, '<:raw', $path or die "open $path: $!\n";
    local $/ = undef;
    my $contents = <$handle>;
    close $handle or die "close $path: $!\n";
    return defined $contents ? $contents : '';
}

sub invoke {
    my (@arguments) = @_;
    my ( $out_handle, $out_path ) =
      tempfile( 'inventory-out-XXXXXX', DIR => $temporary );
    my ( $err_handle, $err_path ) =
      tempfile( 'inventory-err-XXXXXX', DIR => $temporary );
    my $pid = open3(
        my $input,
        '>&' . fileno($out_handle),
        '>&' . fileno($err_handle),
        $^X, $script, @arguments
    );
    close $input or die "close child stdin: $!\n";
    my $waited;
    do { $waited = waitpid $pid, 0 } while $waited == -1 && $! == EINTR;
    die "waitpid: $!\n" unless $waited == $pid;
    my $status = $?;
    seek $out_handle, 0, 0 or die "rewind stdout: $!\n";
    seek $err_handle, 0, 0 or die "rewind stderr: $!\n";
    local $/ = undef;
    my $out = <$out_handle> // '';
    my $err = <$err_handle> // '';
    close $out_handle;
    close $err_handle;
    my $signal = $status & 127;
    my $code =
        $status < 0 ? 255
      : $signal     ? 128 + $signal
      :               $status >> 8;
    return ( $code, $out, $err );
}

sub make_rpm_spec {
    my ( $name, $version, $git ) = @_;
    my $source =
      $git
      ? 'https://github.com/daviduhden/openi2pd/archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz'
      : 'https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz';
    my $release = $git ? 'git%{git_hash}%{?dist}' : '1%{?dist}';
    my $extra =
      $git
      ? "%{!?git_hash:%{error:Define git_hash with the full source commit}}\n%prep\n%autosetup -n openi2pd-%{git_hash}\n"
      : "Source1: source.sha256\n\n%prep\n(cd \"\$(dirname \"%{SOURCE0}\")\" && sha256sum -c \"%{SOURCE1}\")\n%autosetup -n openi2pd-%{version}\nfor required in contrib/selinux/openi2pd.te contrib/selinux/openi2pd.if contrib/selinux/openi2pd.fc docs/packaging/SELINUX.md; do\n  test -f \"\$required\" || exit 1\ndone\n";
    return <<"SPEC";
%bcond_with mail
%bcond_with openpgp
%bcond_with irc
%bcond_with otr
%if %{with openpgp} && %{without mail}
%{error:--with openpgp requires --with mail}
%endif
%if %{with otr} && %{without irc}
%{error:--with otr requires --with irc}
%endif
%if %{with irc} || %{with openpgp}
%global compile_commands 1
%else
%global compile_commands 0
%endif
%if %{with mail} || %{with irc} || %{with openpgp}
%global client_flags -DI2PD_BUILD_MAIL=%{with mail} -DI2PD_BUILD_IRC=%{with irc} -DI2PD_WITH_OTR=%{with otr} -DI2PD_WITH_OPENPGP=%{with openpgp} -DI2PD_APPLICATIONS_REQUIRED=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=%{compile_commands}
%endif
Name: $name
Version: $version
Release: $release
Summary: Fixture package
License: BSD-3-Clause
Source0: $source
$extra
%if %{with openpgp}
BuildRequires: pkgconfig(gpgme) >= 2.3.1
BuildRequires: pkgconfig(gpgme) < 3
BuildRequires: gnupg2 >= 2.4.6
BuildRequires: gnupg2 < 3
%endif
%description
Fixture daemon.

%package tui
Summary: TUI
%description tui
Fixture TUI.

%package tools
Summary: Tools
%description tools
Fixture tools.

%package selinux
Summary: SELinux
Requires(postun): policycoreutils-python-utils
Requires(postun): libselinux-utils
%description selinux
Fixture SELinux.

%package doc
Summary: Docs
%description doc
Fixture docs.

%if %{with mail} && %{without openpgp}
%package mail
Summary: Mail
Conflicts: %{name}-mail-openpgp
%description mail
Fixture mail.
%endif

%if %{with mail} && %{with openpgp}
%package mail-openpgp
Summary: Mail with OpenPGP
Requires: gnupg2 >= 2.4.6
Requires: gnupg2 < 3
Conflicts: %{name}-mail
%description mail-openpgp
Fixture protected mail.
%endif

%build
%if %{with openpgp}
grep -Fq 'I2PD_HAVE_OPENPGP=1' "%{_vpath_builddir}/compile_commands.json" || openpgp_status=\$?
test "\$openpgp_status" -eq 0
grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' "%{_vpath_builddir}/compile_commands.json" || import_status=\$?
test "\$import_status" -eq 0
%endif

%install
bzip2 -9 -c contrib/selinux/%{modulename}.pp > policy.pp.bz2
install -D -m 0644 LICENSE %{buildroot}%{_licensedir}/%{name}/LICENSE
install -D -m 0644 NOTICE %{buildroot}%{_licensedir}/%{name}/NOTICE
install -D -m 0644 tools/LICENSE %{buildroot}%{_licensedir}/%{name}-tools/LICENSE

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/openi2pd.desktop
if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate --no-net \\
    %{buildroot}%{_datadir}/metainfo/openi2pd.metainfo.xml
fi

%post
%systemd_post i2pd.service
%tmpfiles_create i2pd.conf

%post selinux
%selinux_modules_install policy.pp.bz2 || exit \$?
openi2pd_label_port tcp 4444 openi2pd_http_port_t

%preun
%systemd_preun i2pd.service

%postun
%systemd_postun_with_restart i2pd.service

%files
%license %{_licensedir}/%{name}/LICENSE
%license %{_licensedir}/%{name}/NOTICE

%files tui
%{_datadir}/applications/openi2pd.desktop
%{_datadir}/metainfo/openi2pd.metainfo.xml
%{_datadir}/icons/hicolor/scalable/apps/openi2pd.svg

%files tools
%{_licensedir}/%{name}-tools/LICENSE

%files selinux
%{_licensedir}/%{name}-selinux/LICENSE

%files doc
%{_licensedir}/%{name}-doc/LICENSE

%if %{with mail} && %{without openpgp}
%files mail
%license LICENSE NOTICE
%{_bindir}/i2pd-mail
%{_mandir}/man1/i2pd-mail.1*
%endif

%if %{with mail} && %{with openpgp}
%files mail-openpgp
%license LICENSE NOTICE
%{_bindir}/i2pd-mail
%{_mandir}/man1/i2pd-mail.1*
%endif
SPEC
}

sub make_pkgbuild_stable {
    my ( $pkgname, $version, $checksum ) = @_;
    return <<"PKGBUILD";
pkgname=('${pkgname}' '${pkgname}-tui')
pkgver=$version
pkgrel=1
pkgdesc="openi2pd fixture"
arch=('x86_64')
url="https://github.com/daviduhden/openi2pd"
license=('BSD-3-Clause')
depends=('openssl')
options=('!debug')
source=("https://github.com/daviduhden/openi2pd/releases/download/v\$pkgver/openi2pd-\$pkgver-source.tar.gz")
sha256sums=('$checksum')
backup=('etc/i2pd/i2pd.conf')

package_${pkgname}() {
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
  install -Dm0644 NOTICE "\$pkgdir/usr/share/licenses/\$pkgname/NOTICE"
  install -Dm0644 tools/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.i2pd-tools"
  install -Dm0644 docs/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.docs"
}

package_${pkgname}-tui() {
  depends=('hicolor-icon-theme')
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
}
PKGBUILD
}

sub make_srcinfo_stable {
    my ( $pkgname, $version, $checksum ) = @_;
    return <<"SRCINFO";
pkgbase = $pkgname
\tpkgdesc = openi2pd fixture
\tpkgver = $version
\tpkgrel = 1
\turl = https://github.com/daviduhden/openi2pd
\tarch = x86_64
\tlicense = BSD-3-Clause
\toptions = !debug
\tsource = https://github.com/daviduhden/openi2pd/releases/download/v$version/openi2pd-$version-source.tar.gz
\tsha256sums = $checksum
pkgname = $pkgname
pkgname = ${pkgname}-tui
\tdepends = hicolor-icon-theme
SRCINFO
}

sub make_pkgbuild_git {
    my ( $pkgname, $version ) = @_;
    return <<"PKGBUILD";
pkgname=('${pkgname}' '${pkgname}-tui')
pkgver=$version
pkgrel=1
pkgdesc="openi2pd git fixture"
arch=('x86_64')
url="https://github.com/daviduhden/openi2pd"
license=('BSD-3-Clause')
depends=('git')
options=('!debug')
source=("git+https://github.com/daviduhden/openi2pd.git#branch=main")
sha256sums=('SKIP')
backup=('etc/i2pd/i2pd.conf')

package_${pkgname}() {
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
  install -Dm0644 NOTICE "\$pkgdir/usr/share/licenses/\$pkgname/NOTICE"
  install -Dm0644 tools/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.i2pd-tools"
  install -Dm0644 docs/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.docs"
}

package_${pkgname}-tui() {
  depends=('hicolor-icon-theme')
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
}
PKGBUILD
}

sub make_srcinfo_git {
    my ( $pkgname, $version ) = @_;
    return <<"SRCINFO";
pkgbase = $pkgname
\tpkgdesc = openi2pd git fixture
\tpkgver = $version
\tpkgrel = 1
\turl = https://github.com/daviduhden/openi2pd
\tarch = x86_64
\tlicense = BSD-3-Clause
\toptions = !debug
\tsource = git+https://github.com/daviduhden/openi2pd.git#branch=main
\tsha256sums = SKIP
pkgname = $pkgname
pkgname = ${pkgname}-tui
\tdepends = hicolor-icon-theme
SRCINFO
}

sub make_pkgbuild_init {
    my ( $pkgname, $version ) = @_;
    return <<"PKGBUILD";
pkgname=$pkgname
pkgver=$version
pkgrel=1
pkgdesc="openi2pd init fixture"
arch=('any')
url="https://github.com/daviduhden/openi2pd"
license=('BSD-3-Clause')
depends=('openi2pd')
source=('i2pd.openrc')
sha256sums=('SKIP')

package() {
  install -Dm0644 i2pd.openrc "\$pkgdir/etc/init.d/i2pd"
}
PKGBUILD
}

sub make_srcinfo_init {
    my ( $pkgname, $version ) = @_;
    return <<"SRCINFO";
pkgbase = $pkgname
\tpkgdesc = openi2pd init fixture
\tpkgver = $version
\tpkgrel = 1
\turl = https://github.com/daviduhden/openi2pd
\tarch = any
\tlicense = BSD-3-Clause
\tsource = i2pd.openrc
\tsha256sums = SKIP
pkgname = $pkgname
SRCINFO
}

sub make_fixture {
    my ( $product, $published, $digest ) = @_;
    $product   //= $SAMPLE_VERSION;
    $published //= $product;
    $digest    //= $SAMPLE_SHA;
    my $tree = tempdir( DIR => $temporary );
    my ( $major, $minor, $micro ) = split /\./x, $product, 3;
    write_file( $tree, 'libi2pd/version.h', <<"HEADER" );
#ifndef _VERSION_H_
#define _VERSION_H_
#define I2PD_VERSION_MAJOR $major
#define I2PD_VERSION_MINOR $minor
#define I2PD_VERSION_MICRO $micro
#define I2PD_VERSION_PATCH 0
#define I2P_VERSION_MAJOR 0
#define I2P_VERSION_MINOR 9
#define I2P_VERSION_MICRO 70
#endif
HEADER
    write_file( $tree, 'LICENSE',       "BSD-3-Clause fixture license\n" );
    write_file( $tree, 'NOTICE',        "BSD-3-Clause fixture notice\n" );
    write_file( $tree, 'tools/LICENSE', "BSD-3-Clause tools license\n" );
    write_file( $tree, 'docs/LICENSE',  "BSD-3-Clause docs license\n" );

    write_file( $tree, 'debian/control', <<"CONTROL" );
Source: i2pd
Section: net
Priority: optional
Maintainer: Fixture <fixture\@example.invalid>
Build-Depends: debhelper-compat (= 13),
               dh-apparmor,
               dh-sequence-installsysusers,
               cmake (>= 3.24),
               ninja-build,
               g++ (>= 13) | clang (>= 17),
               libboost-program-options-dev (>= 1.81),
               libboost-json-dev (>= 1.81),
               libboost-url-dev (>= 1.81),
               libminiupnpc-dev (>= 2.2.6),
               libssl-dev (>= 3.0.2),
               libncurses-dev,
               pkgconf <pkg.i2pd.irc pkg.i2pd.otr> <pkg.i2pd.mail pkg.i2pd.openpgp>,
               libotr5-dev (>= 4.1.1) <pkg.i2pd.irc pkg.i2pd.otr>,
               libgcrypt20-dev <pkg.i2pd.irc pkg.i2pd.otr>,
               zlib1g-dev,
               libgpgme-dev (>= 1.24.2-3+deb13u1) <pkg.i2pd.mail pkg.i2pd.openpgp>
Standards-Version: 4.7.0
Rules-Requires-Root: no
Homepage: https://github.com/daviduhden/openi2pd

Package: i2pd
Architecture: any
Pre-Depends: \${misc:Pre-Depends}, init-system-helpers (>= 1.54~)
Depends: \${shlibs:Depends}, \${misc:Depends}, \${perl:Depends}, adduser
Suggests: apparmor, i2pd-tui
Description: C++ I2P router
 Fixture description.

Package: i2pd-tui
Architecture: any
Depends: \${shlibs:Depends}, \${misc:Depends}, i2pd (= \${binary:Version})
Breaks: i2pd (<< 2.61.0-3)
Replaces: i2pd (<< 2.61.0-3)
Description: TUI for i2pd
 Fixture description.

Package: i2pd-mail
Architecture: any
Build-Profiles: <pkg.i2pd.mail !pkg.i2pd.openpgp>
Depends: \${shlibs:Depends}, \${misc:Depends}
Suggests: i2pd (= \${binary:Version})
Conflicts: i2pd-mail-openpgp
Description: mail client

Package: i2pd-mail-openpgp
Architecture: amd64 arm64
Build-Profiles: <pkg.i2pd.mail pkg.i2pd.openpgp>
Depends: \${shlibs:Depends}, \${misc:Depends}, \${openpgp:Depends},
         gpg (>= 2.4.6), gpg (<< 3~),
         gpg-agent (>= 2.4.6), gpg-agent (<< 3~)
Suggests: i2pd (= \${binary:Version})
Conflicts: i2pd-mail
Description: mail client with OpenPGP

Package: i2pd-irc
Architecture: any
Build-Profiles: <pkg.i2pd.irc !pkg.i2pd.otr>
Depends: \${shlibs:Depends}, \${misc:Depends}
Suggests: i2pd (= \${binary:Version})
Conflicts: i2pd-irc-otr
Description: IRC client

Package: i2pd-irc-otr
Architecture: any
Build-Profiles: <pkg.i2pd.irc pkg.i2pd.otr>
Depends: \${shlibs:Depends}, \${misc:Depends}
Suggests: i2pd (= \${binary:Version})
Conflicts: i2pd-irc
Description: IRC client with OTR
CONTROL
    write_file( $tree, 'debian/changelog', <<"CHANGELOG" );
i2pd ($product-1) unstable; urgency=medium

  * Fixture release.

 -- Fixture <fixture\@example.invalid>  Fri, 10 Jan 2025 00:00:00 +0000

i2pd (1.2.2-1) unstable; urgency=medium

  * Historical fixture.

 -- Fixture <fixture\@example.invalid>  Thu, 09 Jan 2025 00:00:00 +0000
CHANGELOG
    write_file( $tree, 'debian/rules', <<'RULES' );
#!/usr/bin/make -f
%:
	dh $@

override_dh_auto_configure:
	sh debian/build-driver.sh configure

override_dh_auto_build:
	sh debian/build-driver.sh build

override_dh_auto_clean:
	sh debian/build-driver.sh clean

override_dh_auto_install:
	sh debian/build-driver.sh install "$(CURDIR)"

override_dh_install:
	dh_install
	dh_apparmor --profile-name=usr.bin.i2pd -pi2pd

override_dh_installinit:
	dh_installinit

override_dh_installsysusers:
	install -D -m 0644 debian/i2pd.sysusers \
		debian/i2pd/usr/lib/sysusers.d/i2pd.conf

override_dh_installsystemd:
	dh_installsystemd

override_dh_installtmpfiles:
	install -D -m 0644 debian/i2pd.tmpfiles \
		debian/i2pd/usr/lib/tmpfiles.d/i2pd.conf

override_dh_dwz:
	dh_dwz --no-dwz-multifile

override_dh_missing:
	dh_missing --fail-missing
RULES
    write_file( $tree, 'debian/build-driver.sh', <<'DRIVER' );
#!/bin/sh
set -eu
c_flags=$(dpkg-buildflags --get CFLAGS)
cpp_flags=$(dpkg-buildflags --get CPPFLAGS)
cxx_flags=$(dpkg-buildflags --get CXXFLAGS)
link_flags=$(dpkg-buildflags --get LDFLAGS)
cmake -S build -B build-debian -G Ninja \
  -DI2PD_INSTALL_DOCS=ON \
  -DI2PD_INSTALL_CONFIG=ON \
  -DI2PD_OPENSSL_EXPECT=OpenSSL \
  -DI2PD_SERVICE_MANAGER=none
# DEB_BUILD_OPTIONS parallel=N
printf '%s\n' 'multiple parallel counts in DEB_BUILD_OPTIONS'
case "${DEB_BUILD_OPTIONS-}" in
parallel=*)
	;;
esac
DRIVER
    my @tools = qw(
      autoconf_i2pd b33address b33offlinekeys famtool i2pbase64 keygen
      keyinfo offlinekeys regaddr regaddr_3ld regaddralias routerinfo vain
      verifyhost x25519
    );
    my $daemon_install = <<'INSTALL';
usr/bin/i2pd
usr/share/doc/i2pd/changelog
usr/share/doc/i2pd/LICENSE
usr/share/doc/i2pd/README.md
usr/share/doc/i2pd/NOTICE
usr/share/doc/i2pd/LICENSE.i2pd-tools
usr/share/doc/i2pd/docs
usr/share/doc/i2pd/assets
usr/share/man/man1/i2pd.1
usr/share/man/man1/i2pdctl.1
usr/share/man/man1/openi2pd-tools.1
INSTALL
    $daemon_install .=
      join( "\n", map { "usr/share/man/man1/$_.1" } @tools ) . "\n";
    $daemon_install .= "contrib/apparmor/usr.bin.i2pd etc/apparmor.d\n";
    write_file( $tree, 'debian/i2pd.install',     $daemon_install );
    write_file( $tree, 'debian/i2pd-tui.install', <<'TUIINSTALL' );
usr/bin/i2pd-tui
usr/share/man/man1/i2pd-tui.1
usr/share/applications/openi2pd.desktop
usr/share/metainfo/openi2pd.metainfo.xml
usr/share/icons/hicolor/scalable/apps/openi2pd.svg
usr/share/icons/hicolor/256x256/apps/openi2pd.png
TUIINSTALL
    for my $name (qw(i2pd-mail i2pd-mail-openpgp i2pd-irc i2pd-irc-otr)) {
        ( my $binary = $name ) =~ s/-(?:otr|openpgp)\z//x;
        write_file( $tree, "debian/$name.install", <<"CLIENT" );
usr/bin/$binary
usr/share/man/man1/$binary.1
NOTICE usr/share/doc/$name
CLIENT
    }
    write_file( $tree, 'debian/copyright', <<'COPYRIGHT' );
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: openi2pd

Files: *
Copyright: 2026 Fixture
License: BSD-3-Clause

Files: android/gradle/wrapper/*
Copyright: 2015 the original Gradle wrapper authors
License: Apache-2.0

License: Apache-2.0
 On Debian systems, the complete text of the Apache License 2.0 can be
 found in /usr/share/common-licenses/Apache-2.0.
COPYRIGHT
    write_file( $tree, 'debian/tests/control', <<'TESTCONTROL' );
Tests: smoke
Depends: i2pd, i2pd-tui, perl, openssl, apparmor-utils, desktop-file-utils,
 systemd | sysvinit-core
Restrictions: allow-stderr
TESTCONTROL
    write_file( $tree, 'debian/tests/smoke', <<'SMOKE' );
#!/bin/sh
set -eu
require_file /etc/apparmor.d/usr.bin.i2pd
require_document /usr/share/doc/i2pd/README.md
check_changelog /usr/share/doc/i2pd/changelog.gz
require_file /usr/share/metainfo/openi2pd.metainfo.xml
# verify LICENSE.i2pd-tools payload
desktop-file-validate /usr/share/applications/openi2pd.desktop
if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate --no-net /usr/share/metainfo/openi2pd.metainfo.xml
fi
apparmor_parser -Q -T /etc/apparmor.d/usr.bin.i2pd
SMOKE
    write_file( $tree, 'debian/i2pd.sysusers', "u i2pd - \"i2pd\"\n" );
    write_file( $tree, 'debian/source/format', "3.0 (quilt)\n" );

    write_file( $tree, 'contrib/rpm/i2pd.spec',
        make_rpm_spec( 'i2pd', $product, 0 ) );
    write_file( $tree, 'contrib/rpm/i2pd-git.spec',
        make_rpm_spec( 'i2pd-git', $product, 1 ) );
    write_file( $tree, 'contrib/rpm/source.sha256',
        "$digest  openi2pd-$published-source.tar.gz\n" );
    write_file( $tree, 'contrib/static/i2pd.spec', <<'STATIC' );
Name: i2pd
Version: %{ver}
Release: %{rel}
License: BSD-3-Clause AND Apache-2.0 AND BSL-1.0 AND Zlib AND MIT AND GPL-3.0-or-later WITH GCC-exception-3.1
Source0: i2pd-%{_target_cpu}

%description
Static fixture.

%install
install -D -m 0644 LICENSE %{buildroot}%{_licensedir}/i2pd/LICENSE
install -D -m 0644 NOTICE %{buildroot}%{_licensedir}/i2pd/NOTICE

%post
%systemd_post i2pd.service
%tmpfiles_create i2pd.conf

%preun
%systemd_preun i2pd.service

%postun
%systemd_postun_with_restart i2pd.service

%files
%license %{_licensedir}/i2pd/BUNDLED-NOTICES
%license %{_licensedir}/i2pd/LICENSE
%license %{_licensedir}/i2pd/NOTICE
%{_sysusersdir}/i2pd.conf
%{_tmpfilesdir}/i2pd.conf
STATIC
    write_file( $tree, 'contrib/homebrew/Formula/openi2pd.rb', <<"FORMULA" );
class Openi2pd < Formula
  desc "Fixture"
  homepage "https://github.com/daviduhden/openi2pd"
  url "https://github.com/daviduhden/openi2pd/releases/download/v$published/openi2pd-$published-source.tar.gz"
  sha256 "$digest"
  version "$published"
  license "BSD-3-Clause"

  livecheck do
    url :stable
  end

  depends_on "cmake" => :build
  depends_on "ninja" => :build
  depends_on "boost"
  depends_on :linux
  depends_on "miniupnpc"
  depends_on "ncurses"
  depends_on "openssl\@4"
  depends_on "perl"
  depends_on "zlib-ng-compat"

  conflicts_with "i2pd"
  deny_network_access!

  def install
    doc.install "LICENSE", "NOTICE"
    doc.install "docs/LICENSE" => "LICENSE.docs"
    doc.install "tools/LICENSE" => "LICENSE.i2pd-tools"
  end

  post_install_steps do
  end

  service do
    run [opt_bin/"i2pd"]
    stop_timeout 660
  end

  test do
    system bin/"i2pd", "--version"
  end
end
FORMULA

    write_file( $tree, 'contrib/openbsd/port/Makefile', <<"PORT" );
GH_ACCOUNT = daviduhden
GH_PROJECT = openi2pd
GH_TAGNAME = v$product
DISTNAME = openi2pd-\${GH_TAGNAME:S/^v//}
PKGNAME = i2pd-\${GH_TAGNAME:S/^v//}
WANTLIB += boost_container-mt boost_json-mt boost_program_options-mt boost_url-mt
WANTLIB += c crypto m miniupnpc ncursesw ssl util z
CONFIGURE_STYLE = cmake
CONFIGURE_ARGS = -DI2PD_BUILD_TUI=ON \\
  -DI2PD_BUILD_TOOLS=OFF \\
  -DI2PD_TUI_REQUIRED=ON \\
  -DWITH_LIBRARY=OFF \\
  -DWITH_HARDENING=ON \\
  -DBUILD_TESTING=OFF \\
  -DI2PD_INSTALL_DOCS=OFF \\
  -DI2PD_INSTALL_CONFIG=OFF \\
  -DI2PD_SERVICE_MANAGER=none \\
  -DI2PD_OPENSSL_EXPECT=LibreSSL
NO_TEST = Yes
SEPARATE_BUILD = Yes
WRKSRC = \${WRKDIST}/build
WRKBUILD = \${WRKDIST}/obj

post-install:
\tsh "\${.CURDIR}/install-examples.sh" dirs "\${WRKDIST}" "\${PREFIX}" "\${WRKINST}" "\${.CURDIR}" \${INSTALL_DATA_DIR}
\tsh "\${.CURDIR}/install-examples.sh" data "\${WRKDIST}" "\${PREFIX}" "\${WRKINST}" "\${.CURDIR}" \${INSTALL_DATA}
\tsh "\${.CURDIR}/install-examples.sh" script "\${WRKDIST}" "\${PREFIX}" "\${WRKINST}" "\${.CURDIR}" \${INSTALL_SCRIPT}
PORT
    write_file( $tree, 'contrib/openbsd/port/PLIST', <<'PLIST' );
@newgroup _i2pd:838
@newuser _i2pd:838:838:i2pd:0:0:i2pd account:/var/i2pd:/sbin/nologin
@rcscript ${RCDIR}/i2pd
@mode 0700
share/examples/var/i2pd/README
@sample ${LOCALSTATEDIR}/i2pd/
share/examples/var/i2pd/subscriptions.txt
@sample ${LOCALSTATEDIR}/i2pd/subscriptions.txt
share/examples/etc/i2pd/i2pd.conf
@sample ${SYSCONFDIR}/i2pd/i2pd.conf
share/examples/etc/i2pd/tunnels.conf
@sample ${SYSCONFDIR}/i2pd/tunnels.conf
share/examples/etc/i2pd/tunnels.conf.d/README
@sample ${SYSCONFDIR}/i2pd/tunnels.conf.d/README
share/examples/etc/login.conf.d/i2pd
@sample ${SYSCONFDIR}/login.conf.d/i2pd
share/doc/i2pd/LICENSE
share/doc/i2pd/NOTICE
share/doc/i2pd/LICENSE.i2pd-tools
share/applications/openi2pd.desktop
share/metainfo/openi2pd.metainfo.xml
share/icons/hicolor/256x256/apps/openi2pd.png
share/icons/hicolor/scalable/apps/openi2pd.svg
man/man1/i2pd.1
man/man1/i2pd-tui.1
PLIST
    write_file( $tree, 'contrib/openbsd/port/install-examples.sh',
        <<'INSTALLER' );
#!/bin/sh
set -eu
phase=$1
prefix=$2
source_root=$3
case "$phase" in
dirs)
	"$@" "$prefix/share/examples/etc/i2pd"
	"$@" "$prefix/share/examples/etc/i2pd/i2pd.conf"
	"$@" "$prefix/share/examples/etc/i2pd/tunnels.conf"
	"$@" "$prefix/share/examples/etc/i2pd/tunnels.conf.d/README"
	"$@" "$prefix/share/examples/etc/login.conf.d/i2pd"
	"$@" "$prefix/share/examples/var/i2pd"
	"$@" "$prefix/share/examples/var/i2pd/README"
	"$@" "$prefix/share/examples/var/i2pd/subscriptions.txt"
	"$@" "$prefix/share/doc/i2pd"
	;;
data)
	"$@" "$source_root/LICENSE" "$prefix/share/doc/i2pd/LICENSE"
	"$@" "$source_root/NOTICE" "$prefix/share/doc/i2pd/NOTICE"
	"$@" "$source_root/tools/LICENSE" "$prefix/share/doc/i2pd/LICENSE.i2pd-tools"
	;;
script)
	;;
esac
INSTALLER
    write_file(
        $tree,
        'contrib/openbsd/port/pkg/DESCR',
        "openi2pd is a C++ implementation fixture\n"
    );
    write_file(
        $tree,
        'contrib/openbsd/port/pkg/var-i2pd.README',
        "state marker\n"
    );
    write_file( $tree, 'contrib/openi2pd.desktop', <<'DESKTOP' );
# See the LICENSE file at the top of the project tree for copyright
# and license details.
[Desktop Entry]
Type=Application
Name=OpenI2Pd TUI
Comment=Monitor and control the running OpenI2Pd router in a terminal
Exec=i2pd-tui
Icon=openi2pd
Terminal=true
DESKTOP
    write_file( $tree, 'contrib/openi2pd.metainfo.xml', <<'METAINFO' );
<?xml version="1.0" encoding="UTF-8"?>
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->
<component type="desktop-application">
  <id>dev.uhden.i2pd</id>
  <metadata_license>FSFAP</metadata_license>
  <project_license>BSD-3-Clause</project_license>
  <name>OpenI2Pd TUI</name>
  <summary>Monitor and control the running OpenI2Pd router in a terminal</summary>
  <description>
    <p>Fixture description.</p>
  </description>
  <launchable type="desktop-id">openi2pd.desktop</launchable>
  <provides>
    <binary>i2pd-tui</binary>
  </provides>
  <url type="homepage">https://github.com/daviduhden/openi2pd</url>
  <url type="bugtracker">https://github.com/daviduhden/openi2pd/issues</url>
  <icon type="stock">openi2pd</icon>
</component>
METAINFO

    for my $sample (
        qw(
        contrib/openbsd/i2pd.conf contrib/tunnels.conf
        contrib/tunnels.d/README contrib/openbsd/i2pd.login
        )
      )
    {
        write_file( $tree, $sample, "fixture sample\n" );
    }

    write_file( $tree, 'contrib/gentoo/metadata/layout.conf', <<'LAYOUT' );
# fixture overlay layout
masters = gentoo
thin-manifests = true
LAYOUT
    write_file( $tree, 'contrib/gentoo/profiles/repo_name', "openi2pd\n" );
    write_file( $tree, 'contrib/gentoo/README.md', "Gentoo fixture\n" );
    write_file( $tree, 'contrib/gentoo/net-vpn/openi2pd/metadata.xml',
        <<'GENTOOMETA' );
<?xml version="1.0" encoding="UTF-8"?>
<pkgmetadata>
  <longdescription>fixture</longdescription>
  <use><flag name="systemd">fixture</flag></use>
  <upstream><remote-id type="github">daviduhden/openi2pd</remote-id></upstream>
  <maintainer type="person"><email>fixture@example.invalid</email></maintainer>
</pkgmetadata>
GENTOOMETA
    write_file( $tree, 'contrib/gentoo/acct-group/i2pd/i2pd-0.ebuild',
        <<'ACCTGROUP' );
EAPI=8
inherit acct-group
ACCT_GROUP_ID=-1
ACCTGROUP
    write_file( $tree, 'contrib/gentoo/acct-user/i2pd/i2pd-0.ebuild',
        <<'ACCTUSER' );
EAPI=8
inherit acct-user
ACCT_USER_ID=-1
ACCT_USER_GROUPS=(i2pd)
ACCT_USER_HOME=/var/lib/i2pd
ACCTUSER
    write_file( $tree,
        "contrib/gentoo/net-vpn/openi2pd/openi2pd-$product.ebuild",
        <<'EBUILD' );
EAPI=8
inherit cmake
DESCRIPTION="fixture"
HOMEPAGE="https://github.com/daviduhden/openi2pd"
SRC_URI="https://github.com/daviduhden/openi2pd/releases/download/v${PV}/openi2pd-${PV}-source.tar.gz"
LICENSE="BSD-3-Clause"
SLOT="0"
KEYWORDS=""
IUSE="systemd"
BDEPEND="dev-build/ninja"
RDEPEND="!net-vpn/i2pd acct-group/i2pd acct-user/i2pd dev-lang/perl >=dev-libs/boost-1.81 >=dev-libs/openssl-3.0.2:0= >=net-libs/miniupnpc-2.2.6 sys-libs/ncurses:0= sys-libs/zlib"
CMAKE_MAKEFILES_GENERATOR=Ninja
CMAKE_USE_DIR="${S}/build"
src_configure() {
	local service_manager="openrc"
	use systemd && service_manager="systemd"
	local mycmakeargs=(
		-DWITH_BINARY=ON
		-DWITH_LIBRARY=OFF
		-DI2PD_BUILD_TUI=ON
		-DI2PD_BUILD_TOOLS=ON
		-DI2PD_INSTALL_CONFIG=ON
		-DI2PD_SERVICE_MANAGER=${service_manager}
	)
	cmake_src_configure
}
src_install() {
	cmake_src_install
}
EBUILD
    write_file( $tree, 'contrib/nix/openi2pd.nix', <<"NIXPKG" );
{ lib, stdenv, cmake, ninja, perl, boost, openssl, zlib, miniupnpc, ncurses
, withOpenpgp ? false, pkg-config ? null, gpgme ? null, gnupg ? null
, src ? lib.cleanSourceWith {
    src = ../..;
    filter = path: _type:
      !(builtins.elem (baseNameOf path) [ ".git" ".agents" "AGENTS.md" ]);
  }
, version ? "$product" }:
assert lib.assertMsg (!withOpenpgp || (pkg-config != null && gpgme != null && gnupg != null))
  "withOpenpgp requires pkg-config, gpgme and gnupg";
assert lib.assertMsg (!withOpenpgp || withMail) "withOpenpgp requires withMail";
stdenv.mkDerivation {
  pname = "openi2pd";
  inherit version src;
  cmakeBuildDir = "build-nix";
  cmakeDir = "../build";
  nativeBuildInputs = [ cmake ninja perl ] ++ lib.optional (withOtr || withOpenpgp) pkg-config;
  buildInputs = [ boost openssl zlib miniupnpc ncurses ]
    ++ lib.optionals withOpenpgp [ gpgme gnupg ];
  cmakeFlags = [
    "-DBUILD_TESTING=OFF"
    "-DWITH_BINARY=ON"
    "-DWITH_LIBRARY=OFF"
    "-DI2PD_BUILD_TUI=ON"
    "-DI2PD_BUILD_TOOLS=ON"
    "-DI2PD_INSTALL_DOCS=ON"
    "-DI2PD_INSTALL_CONFIG=OFF"
    "-DI2PD_SERVICE_MANAGER=none"
    (lib.cmakeBool "I2PD_WITH_OPENPGP" withOpenpgp)
    (lib.cmakeBool "CMAKE_EXPORT_COMPILE_COMMANDS" (withIrc || withOpenpgp))
  ];
  postInstall = lib.optionalString withOpenpgp ''
    providerStatus=0
    grep -Fq 'I2PD_HAVE_OPENPGP=1' compile_commands.json || providerStatus=\$?
    test "\$providerStatus" = 0
    importStatus=0
    grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' compile_commands.json || importStatus=\$?
    test "\$importStatus" = 0
  '';
  meta = with lib; { license = licenses.bsd3; platforms = platforms.linux; };
}
NIXPKG
    write_file( $tree, 'contrib/nix/nixos-module.nix', <<'NIXMOD' );
{ config, lib, pkgs, ... }:
let cfg = config.services.openi2pd; in {
  options.services.openi2pd = {
    enable = lib.mkEnableOption "fixture";
    package = lib.mkOption { type = lib.types.package; default = pkgs.openi2pd; };
  };
  config = lib.mkIf cfg.enable {
    users.groups.i2pd = { };
    users.users.i2pd = { isSystemUser = true; group = "i2pd"; home = "/var/lib/i2pd"; };
    systemd.services.i2pd = {
      description = "OpenI2Pd I2P router";
      wantedBy = [ "multi-user.target" ];
      startLimitIntervalSec = 300;
      startLimitBurst = 5;
      environment.OPENI2PD_RESTART = "systemd-v1";
      serviceConfig = {
        Type = "exec";
        User = "i2pd";
        Group = "i2pd";
        WorkingDirectory = "/var/lib/i2pd";
        StateDirectory = "i2pd";
        StateDirectoryMode = "0700";
        RuntimeDirectory = "i2pd";
        RuntimeDirectoryMode = "0700";
        LogsDirectory = "i2pd";
        LogsDirectoryMode = "0700";
        UMask = "0077";
        ExecStart = "${cfg.package}/bin/i2pd --conf=/etc/i2pd/i2pd.conf --tunconf=/etc/i2pd/tunnels.conf --tunnelsdir=/etc/i2pd/tunnels.conf.d --certsdir=${cfg.package}/share/i2pd/certificates --datadir=/var/lib/i2pd --pidfile=/run/i2pd/i2pd.pid --service --foreground --log=stdout";
        KillSignal = "SIGINT";
        KillMode = "mixed";
        TimeoutStopSec = 660;
        SendSIGKILL = true;
        SuccessExitStatus = [ 75 ];
        RestartForceExitStatus = [ 75 ];
        Restart = "on-failure";
        LimitNOFILE = 8192;
        NoNewPrivileges = true;
        RestrictAddressFamilies = [ "AF_UNIX" "AF_INET" "AF_INET6" "AF_NETLINK" ];
        ProtectKernelLogs = true;
        MemoryDenyWriteExecute = true;
        ProtectSystem = "strict";
        CapabilityBoundingSet = "";
        ReadWritePaths = [ "/var/lib/i2pd" "/run/i2pd" ];
        SyslogIdentifier = "open-i2pd";
      };
    };
  };
}
NIXMOD
    write_file( $tree, 'contrib/nix/README.md',     "Nix fixture\n" );
    write_file( $tree, 'contrib/guix/openi2pd.scm', <<"GUIXPKG" );
(define-module (openi2pd)
  #:use-module (guix gexp)
  #:use-module (guix licenses)
  #:use-module (guix packages)
  #:use-module (guix build-system cmake)
  #:use-module (gnu packages boost)
  #:use-module (gnu packages cmake)
  #:use-module (gnu packages compression)
  #:use-module (gnu packages gnupg)
  #:use-module (gnu packages ncurses)
  #:use-module (gnu packages ninja)
  #:use-module (gnu packages perl)
  #:use-module (gnu packages tls)
  #:use-module (gnu packages upnp)
  #:export (openi2pd openi2pd-package))
(define* (openi2pd-package
          #:key
          (source
           (local-file "../../" "openi2pd-checkout"
                       #:recursive? #t
                       #:select? (lambda (path _stat)
                                   (not (member (basename path)
                                                '(".git" ".agents" "AGENTS.md"))))))
          (version "$product")
          (openpgp? #f))
  (when (and openpgp? (not mail?))
    (error "OpenPGP requires the mail client"))
  (package
    (name "openi2pd")
    (version version)
    (source source)
    (build-system cmake-build-system)
    (arguments
     (list #:tests? #f
           #:phases #~(modify-phases %standard-phases
                       (replace 'configure
                         (lambda _ (apply invoke "cmake" "../build" '())))
                       (replace 'install (lambda _ (invoke "ninja" "install")))
                       (add-after 'install 'check-client-files
                         (lambda* (#:key outputs #:allow-other-keys)
                           (when #\$openpgp?
                             (let ((provider-status
                                    (system* "grep" "-Fq" "I2PD_HAVE_OPENPGP=1"
                                             "compile_commands.json"))
                                   (import-status
                                    (system* "grep" "-Fq" "I2PD_HAVE_GPGME_IMPORT=1"
                                             "compile_commands.json")))
                               (unless (and (equal? (status:exit-val provider-status) 0)
                                            (equal? (status:exit-val import-status) 0))
                                 (error "Unexpected OpenPGP provider selection")))))))
           #:configure-flags
           #~(list "-GNinja"
                   "-DWITH_BINARY=ON"
                   "-DWITH_LIBRARY=OFF"
                   "-DI2PD_BUILD_TUI=ON"
                   "-DI2PD_BUILD_TOOLS=ON"
                   "-DI2PD_INSTALL_DOCS=ON"
                   "-DI2PD_INSTALL_CONFIG=OFF"
                   "-DI2PD_SERVICE_MANAGER=none"
                   #\$(if openpgp? "-DI2PD_WITH_OPENPGP=ON" "-DI2PD_WITH_OPENPGP=OFF")
                   #\$(if (or irc? openpgp?) "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
                             "-DCMAKE_EXPORT_COMPILE_COMMANDS=OFF"))))
    (native-inputs (list cmake ninja perl))
    (inputs (append (list boost miniupnpc ncurses openssl zlib)
                    (if (or otr? openpgp?) (list (specification->package "pkg-config")) '())
                    (if openpgp? (list gpgme-2 gnupg) '())))
    (license bsd-3-clause)))
(define-public openi2pd (openi2pd-package))
GUIXPKG
    write_file( $tree, 'contrib/guix/openi2pd-service.scm', <<'GUIXSVC' );
(define-module (openi2pd-service)
  #:use-module (guix gexp)
  #:use-module (guix records)
  #:use-module (gnu services)
  #:use-module (gnu services shepherd)
  #:export (openi2pd-service-type))
(define openi2pd-service-type
  (service-type
   (name 'openi2pd)
   (extensions
    (list (service-extension shepherd-root-service-type
                             (lambda (config)
                               (list (shepherd-service
                                      (provision '(i2pd))
                                      (start
                                       #~(make-forkexec-constructor
                                          (list "/bin/i2pd"
                                                "--service"
                                                "--foreground"
                                                "--conf=/etc/i2pd/i2pd.conf"
                                                "--tunconf=/etc/i2pd/tunnels.conf"
                                                "--tunnelsdir=/etc/i2pd/tunnels.conf.d"
                                                "--certsdir=/usr/share/i2pd/certificates"
                                                "--datadir=/var/lib/i2pd"
                                                "--pidfile=/run/i2pd/i2pd.pid"
                                                "--log=syslog")
                                          #:user "i2pd"
                                          #:group "i2pd"))
                                      (stop #~(make-kill-destructor SIGINT
                                                                   #:grace-period 660))))))
          (service-extension account-service-type
                             (const (list (user-group (name "i2pd"))
                                          (user-account (name "i2pd")
                                                        (group "i2pd")))))
          (service-extension activation-service-type
                             (const #~(begin (chmod "/var/lib/i2pd" #o700)
                                             (chmod "/run/i2pd" #o700)
                                             (chmod "/var/log/i2pd" #o700))))))
   (default-value (openi2pd-configuration))
   (description "fixture"))))
GUIXSVC
    write_file( $tree, 'contrib/guix/README.md', "Guix fixture\n" );

    write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', <<'APPARMOR' );
#include <tunables/global>

profile i2pd /{usr/,}bin/i2pd flags=(attach_disconnected) {
  #include <abstractions/base>
  #include <abstractions/ssl_certs>
  / r,
  /var/ r,
  /var/lib/ r,
  /var/log/ r,
  /etc/i2pd/** r,
  /var/lib/i2pd/ rwk,
  /var/lib/i2pd/** rwk,
  /var/log/i2pd/** rw,
  /{var/,}run/i2pd/*.sock rw,
  /{usr/,}bin/i2pd mixr,
  @{system_share_dirs}/i2pd/** r,
  #include if exists <local/usr.bin.i2pd>
}
APPARMOR
    write_file( $tree, 'contrib/apparmor/usr.bin.i2pd-tui', <<'APPARMOR' );
#include <tunables/global>

profile i2pd-tui /{usr/,}bin/i2pd-tui flags=(attach_disconnected) {
  #include <abstractions/base>
  /etc/i2pd/ r,
  /etc/i2pd/** r,
  owner @{HOME}/.i2pd/ r,
  owner @{HOME}/.i2pd/i2pd.conf r,
  owner @{HOME}/.i2pd/i2pd-tui.sock rw,
  owner @{HOME}/ r,
  owner @{HOME}/.openi2pd-tui.{conf,keys,tmp} rw,
  /var/lib/i2pd/i2pd-tui.sock rw,
  /{var/,}run/i2pd/*.sock rw,
  /dev/tty rw,
  #include if exists <local/usr.bin.i2pd-tui>
}
APPARMOR
    write_file( $tree, 'contrib/apparmor/docker-i2pd', <<'APPARMOR' );
#include <tunables/global>

profile docker-i2pd flags=(attach_disconnected,mediate_deleted) {
  #include <abstractions/base>
  #include <abstractions/ssl_certs>
  / r,
  /home/ r,
  /home/i2pd/ r,
  /home/i2pd/data/ rw,
  deny /home/i2pd/data/i2pd.conf w,
  /home/i2pd/data/** rw,
  #include if exists <local/docker-i2pd>
}
APPARMOR

    write_file(
        $tree,
        'contrib/arch/openi2pd/PKGBUILD',
        make_pkgbuild_stable( 'openi2pd', $published, $digest )
    );
    write_file(
        $tree,
        'contrib/arch/openi2pd/.SRCINFO',
        make_srcinfo_stable( 'openi2pd', $published, $digest )
    );
    write_file(
        $tree,
        'contrib/arch/openi2pd-git/PKGBUILD',
        make_pkgbuild_git( 'openi2pd-git', $published )
    );
    write_file(
        $tree,
        'contrib/arch/openi2pd-git/.SRCINFO',
        make_srcinfo_git( 'openi2pd-git', $published )
    );
    write_file(
        $tree,
        'contrib/artix/openi2pd/PKGBUILD',
        make_pkgbuild_stable( 'openi2pd', $published, $digest )
    );
    write_file(
        $tree,
        'contrib/artix/openi2pd/.SRCINFO',
        make_srcinfo_stable( 'openi2pd', $published, $digest )
    );
    write_file(
        $tree,
        'contrib/artix/openi2pd-openrc/PKGBUILD',
        make_pkgbuild_init( 'openi2pd-openrc', $published )
    );
    write_file(
        $tree,
        'contrib/artix/openi2pd-openrc/.SRCINFO',
        make_srcinfo_init( 'openi2pd-openrc', $published )
    );

    for my $page (qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools)) {
        ( my $upper = uc $page ) =~ s/[^A-Z0-9]/_/gx;
        write_file( $tree, "man/$page.1", <<"MAN" );
.\\" fixture
.Dd January 10, 2025
.Dt $upper 1
.Os OpenI2Pd $product
.Sh NAME
.Nm $page
MAN
    }
    for my $tool (@tools) {
        write_file( $tree, "man/$tool.1", ".so man1/openi2pd-tools.1\n" );
    }
    write_file( $tree, 'tools/scripts/i2pdctl', <<"CTL" );
#!/usr/bin/env perl
use strict;
use warnings;
my \$VERSION = '$product';
CTL

    my @docs = qw(
      README.md DEBIAN.md DEVUAN.md UBUNTU.md APPARMOR.md ARCH.md ARTIX.md
      PACMAN.md FEDORA.md FEDORA-ATOMIC.md SELINUX.md HOMEBREW.md
      REPRODUCIBILITY.md COMPATIBILITY.md INIT-SYSTEMS.md
      GENTOO.md NIX.md GUIX.md WINDOWS.md FREEBSD.md NETBSD.md MACOS.md
    );
    my %new_doc_tokens = (
        'GENTOO.md' =>
'Source review only. Build and runtime tests are pending. contrib/gentoo KEYWORDS="" Manifest acct-user/i2pd !net-vpn/i2pd -DI2PD_SERVICE_MANAGER OpenRC systemd',
        'NIX.md' =>
'Source review only. Build and runtime tests are pending. contrib/nix WITH_LIBRARY=OFF services.openi2pd i2pd.service KillMode=mixed TimeoutStopSec=660 flake.lock withOpenpgp = true; gpgme gnupg I2PD_HAVE_OPENPGP=1 2.3.1',
        'GUIX.md' =>
'Source review only. Build and runtime tests are pending. contrib/guix cmake-build-system shepherd-root-service-type SIGINT 660 local-file 0700 #:openpgp? #t gpgme-2 gnupg I2PD_HAVE_OPENPGP=1 2.3.1',
        'WINDOWS.md' =>
'Source review only. Build and runtime tests are pending. openi2pd.chm i2pdctl runtime-licenses %APPDATA% build_mingw.cmd Windows 10 x86_64',
        'FREEBSD.md' =>
'Source review only. Build and runtime tests are pending. CMake FreeBSD rc.d pledge Blocked not supported I2PD_EXPERIMENTAL_UNIX Capsicum SCM_CREDS2',
        'NETBSD.md' =>
'Source review only. Build and runtime tests are pending. CMake NetBSD rc.d /usr/pkg I2PD_EXPERIMENTAL_UNIX not supported',
        'MACOS.md' =>
'Source review only. Build and runtime tests are pending. CMake Darwin launchd depends_on :linux Blocked not supported I2PD_EXPERIMENTAL_UNIX SOCK_SEQPACKET',
    );
    write_file( $tree, 'docs/index.md', "# Fixture documentation\n" );
    my @nav = (
        "site_name: fixture",
        "nav:",
        "  - Home: index.md",
        "  - Packaging:",
    );

    for my $doc (@docs) {
        push @nav, "      - $doc: packaging/$doc";
        my $body =
          $doc eq 'README.md'
          ? "# $doc\n\nSee [Fedora](FEDORA.md).\nI2PD_WITH_OPENPGP=ON --with openpgp withOpenpgp = true; #:openpgp? #t i2pd-mail-openpgp\n"
          : $doc eq 'FEDORA.md'
          ? "# $doc\n\nSee [overview](README.md).\n--with openpgp pkgconfig(gpgme) >= 2.3.1 gnupg2 >= 2.4.6 i2pd-mail-openpgp 2.0.1-6.fc44\n"
          : $doc eq 'COMPATIBILITY.md'
          ? "# $doc\n\nSee [overview](README.md).\nOpenPGP gpgme-2 2.0.1-6.fc44\n"
          : "# $doc\n\nSee [overview](README.md).\n";
        if ( exists $new_doc_tokens{$doc} ) {
            $body .= "\n" . $new_doc_tokens{$doc} . "\n";
        }
        write_file( $tree, "docs/packaging/$doc", $body );
    }
    write_file( $tree, 'docs/mkdocs.yml', join( "\n", @nav ) . "\n" );
    return $tree;
}

sub snapshot_tree {
    my ($root) = @_;
    my @entries;
    my $walk;
    $walk = sub {
        my ( $directory, $relative ) = @_;
        opendir my $handle, $directory or die "opendir $directory: $!\n";
        my @names = sort grep { $_ ne '.' && $_ ne '..' } readdir $handle;
        closedir $handle;
        for my $name (@names) {
            my $path = File::Spec->catfile( $directory, $name );
            my $key  = length $relative ? "$relative/$name" : $name;
            if ( -d $path && !-l $path ) {
                push @entries, "D $key";
                $walk->( $path, $key );
            }
            elsif ( -f $path ) {
                my $contents = read_file($path);
                push @entries,
                    "F $key "
                  . length($contents) . ' '
                  . unpack( 'H*', $contents );
            }
        }
    };
    $walk->( $root, '' );
    return join "\n", @entries;
}

my ( $code, $out, $err );

( $code, $out, $err ) = invoke('--help');
is( $code, 0, '--help exits 0' );

sub literal_pattern {
    my ( $text, $suffix ) = @_;
    return qr/\Q$text\E.*\Q$suffix\E/x if defined $suffix;
    return qr/\Q$text\E/x;
}

like(
    $out,
    literal_pattern('check-packaging-inventory.pl'),
    '--help prints usage to stdout'
);
is( $err, '', '--help writes no stderr' );

( $code, $out, $err ) = invoke('--definitely-unknown');
is( $code, 2,  'unknown option exits 2' );
is( $out,  '', 'unknown option writes no stdout' );
like( $err, qr/invalid arguments/, 'unknown option reports usage' );

( $code, $out, $err ) = invoke( '--root', "$temporary/missing-root" );
is( $code, 2, 'missing root exits 2' );
like( $err, literal_pattern('--root'), 'missing root diagnostic names option' );

my $baseline = make_fixture();
my $published_digest =
  'c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3';
for my $case (
    [ '4.1.0', $published_digest, 0, 'pinned predecessor' ],
    [ '4.1.0', $NEW_SHA,          1, 'unknown predecessor digest' ],
    [ '4.2.0', $published_digest, 1, 'relabeled predecessor' ],
    [ '4.2.0', $NEW_SHA,          0, 'synchronized new archive' ],
  )
{
    my ( $published, $digest, $expected, $label ) = @{$case};
    my $tree = make_fixture( '4.2.0', $published, $digest );
    ( $code, $out, $err ) = invoke( '--root', $tree );
    is( $code, $expected, "inventory transition: $label" );
    like( $err, literal_pattern( 'source version ', ' does not match' ),
        $label )
      if $expected;
}
my $published_420 =
  '23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1';
for my $case (
    [ '4.2.0', $published_420, 0, '4.3 pinned predecessor' ],
    [ '4.2.0', $NEW_SHA,       1, '4.3 unknown predecessor digest' ],
    [ '4.3.0', $published_420, 1, '4.3 relabeled predecessor' ],
    [ '4.3.0', $NEW_SHA,       0, '4.3 synchronized new archive' ],
  )
{
    my ( $published, $digest, $expected, $label ) = @{$case};
    my $tree = make_fixture( '4.3.0', $published, $digest );
    ( $code, $out, $err ) = invoke( '--root', $tree );
    is( $code, $expected, "inventory transition: $label" );
    like( $err, literal_pattern( 'source version ', ' does not match' ),
        $label )
      if $expected;
}
my $published_430 =
  'bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a';
for my $case (
    [ '4.3.0', $published_430, 0, '4.3.1 pinned predecessor' ],
    [ '4.3.0', $NEW_SHA,       1, '4.3.1 unknown predecessor digest' ],
    [ '4.3.1', $published_430, 1, '4.3.1 relabeled predecessor' ],
    [ '4.3.1', $NEW_SHA,       0, '4.3.1 synchronized new archive' ],
  )
{
    my ( $published, $digest, $expected, $label ) = @{$case};
    my $tree = make_fixture( '4.3.1', $published, $digest );
    ( $code, $out, $err ) = invoke( '--root', $tree );
    is( $code, $expected, "inventory transition: $label" );
    like( $err, literal_pattern( 'source version ', ' does not match' ),
        $label )
      if $expected;
}
my $before = snapshot_tree($baseline);
( $code, $out, $err ) = invoke( '--root', $baseline );
is( $code, 0,  'baseline fixture passes' );
is( $err,  '', 'baseline fixture emits no diagnostics' );
like(
    $out,
    literal_pattern('packaging inventory is consistent for 1.2.3'),
    'baseline summary names product version'
);
is( snapshot_tree($baseline),
    $before,
    'checker leaves the complete fixture tree byte-for-byte unchanged' );

my $missing_fixture = make_fixture();
unlink "$missing_fixture/debian/control"
  or die "remove control fixture: $!\n";
( $code, $out, $err ) = invoke( '--root', $missing_fixture );
is( $code, 1, 'missing required file exits 1' );
like(
    $err,
    literal_pattern('debian/control: missing'),
    'missing required file diagnostic names the path'
);

sub mutated_check {
    my ($mutate)        = @_;
    my $tree            = make_fixture();
    my $before_mutation = snapshot_tree($tree);
    $mutate->($tree);
    my $after_mutation = snapshot_tree($tree);
    isnt( $after_mutation, $before_mutation,
        'fixture mutation changed the witnessed tree' );
    my ( $exit_code, $stdout, $stderr ) = invoke( '--root', $tree );
    is( snapshot_tree($tree), $after_mutation,
        'checker leaves a mutated tree unchanged' );
    return ( $exit_code, $stdout, $stderr );
}

# AppStream metadata and desktop launcher consistency.
my ( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.metainfo.xml");
        $text =~ s{<id>dev[.]uhden[.]i2pd</id>}{<id>other.i2pd</id>}x;
        write_file( $tree, 'contrib/openi2pd.metainfo.xml', $text );
    }
);
is( $exit_code, 1, 'AppStream component ID mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/openi2pd.metainfo.xml', '<id>dev.uhden.i2pd</id>'
    ),
    'AppStream checker requires the reverse-DNS component ID'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.metainfo.xml");
        $text =~ s{
            <metadata_license>FSFAP</metadata_license>
        }{<metadata_license>CC0-1.0</metadata_license>}x;
        write_file( $tree, 'contrib/openi2pd.metainfo.xml', $text );
    }
);
is( $exit_code, 1, 'AppStream metadata license mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/openi2pd.metainfo.xml',
        '<metadata_license>FSFAP</metadata_license>'
    ),
    'AppStream checker requires FSFAP metadata licensing'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.metainfo.xml");
        $text =~
          s{https://github.com/daviduhden/openi2pd/issues}{https://example.invalid/issues}x;
        write_file( $tree, 'contrib/openi2pd.metainfo.xml', $text );
    }
);
is( $exit_code, 1, 'AppStream invented URL exits 1' );
like(
    $stderr,
    literal_pattern('contrib/openi2pd.metainfo.xml', 'unexpected URL'),
    'AppStream checker rejects URLs outside the existing project links'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.desktop");
        $text =~ s/^Icon=openi2pd$/Icon=i2pd/mx;
        write_file( $tree, 'contrib/openi2pd.desktop', $text );
    }
);
is( $exit_code, 1, 'desktop icon mismatch exits 1' );
like(
    $stderr,
    literal_pattern('contrib/openi2pd.desktop', 'Icon=openi2pd'),
    'checker cross-checks the desktop stock icon name'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.desktop");
        $text =~ s/^Name=OpenI2Pd\x20TUI$/Name=openi2pd TUI/mx;
        write_file( $tree, 'contrib/openi2pd.desktop', $text );
    }
);
is( $exit_code, 1, 'desktop visible name casing mismatch exits 1' );
like(
    $stderr,
    literal_pattern('contrib/openi2pd.desktop', 'Name=OpenI2Pd TUI'),
    'checker requires the OpenI2Pd desktop display name'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openi2pd.metainfo.xml");
        $text =~ s{<name>OpenI2Pd\x20TUI</name>}{<name>openi2pd TUI</name>}x;
        write_file( $tree, 'contrib/openi2pd.metainfo.xml', $text );
    }
);
is( $exit_code, 1, 'AppStream visible name casing mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/openi2pd.metainfo.xml', '<name>OpenI2Pd TUI</name>'
    ),
    'AppStream checker requires the OpenI2Pd display name'
);

# Version parity and strict header parsing.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openbsd/port/Makefile");
        $text =~ s/^GH_TAGNAME[ ]=[ ]v1[.]2[.]3$/GH_TAGNAME = v9.9.9/mx;
        write_file( $tree, 'contrib/openbsd/port/Makefile', $text );
    }
);
is( $exit_code, 1, 'OpenBSD tag mismatch exits 1' );
like(
    $stderr,
    literal_pattern( 'contrib/openbsd/port/Makefile', 'GH_TAGNAME' ),
    'OpenBSD tag mismatch names the Makefile assignment'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/libi2pd/version.h");
        $text .= "#define I2PD_VERSION_MAJOR 1\n";
        write_file( $tree, 'libi2pd/version.h', $text );
    }
);
is( $exit_code, 1, 'duplicate product version declaration exits 1' );
like(
    $stderr,
    literal_pattern( 'libi2pd/version.h', 'duplicate product MAJOR' ),
    'duplicate header declaration diagnostic names the field'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/man/i2pd.1");
        $text =~ s/^\.Os\x20OpenI2Pd\x201[.]2[.]3$/.Os openi2pd 1.2.3/mx;
        write_file( $tree, 'man/i2pd.1', $text );
    }
);
is( $exit_code, 1, 'man .Os display casing mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'man/i2pd.1', 'missing or duplicate .Os OpenI2Pd version'
    ),
    'man checker requires the OpenI2Pd .Os display name'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/nixos-module.nix");
        $text =~ s/description\x20=\x20"OpenI2Pd\x20I2P\x20router";/description = "openi2pd I2P router";/mx;
        write_file( $tree, 'contrib/nix/nixos-module.nix', $text );
    }
);
is( $exit_code, 1, 'NixOS service description casing mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'NixOS module contract: description = "OpenI2Pd I2P router"'
    ),
    'NixOS module checker requires the OpenI2Pd service description'
);

# Optional clients, store inputs and per-user profile boundaries.
for my $case (
    [ 'debian/control', 'pkgconf <pkg.i2pd.irc pkg.i2pd.otr>', 'pkgconf',
      'pkgconf has incorrect provider build dependencies' ],
    [ 'debian/control', 'libgpgme-dev (>= 1.24.2-3+deb13u1)',
      'libgpgme-dev (>= 1.24.2-3)',
      'libgpgme-dev has incorrect provider build dependencies' ],
    [ 'debian/control', 'libgpgme-dev (>= 1.24.2-3+deb13u1) <pkg.i2pd.mail pkg.i2pd.openpgp>',
      'libgpgme-dev (>= 1.24.2-3+deb13u1) <pkg.i2pd.mail>',
      'libgpgme-dev has incorrect provider build dependencies' ],
    [ 'debian/control', "zlib1g-dev,\n               libgpgme-dev",
      "zlib1g-dev\nBuild-Depends-Indep: libgpgme-dev",
      'libgpgme-dev has incorrect provider build dependencies' ],
    [ 'debian/control', 'zlib1g-dev', 'zlib1g-dev, gpg-agent',
      'OpenPGP engine packages are runtime dependencies' ],
    [ 'debian/control', 'Build-Profiles: <pkg.i2pd.mail !pkg.i2pd.openpgp>',
      'Build-Profiles: <pkg.i2pd.mail>', 'i2pd-mail has incorrect Build-Profiles' ],
    [ 'debian/control', 'Build-Profiles: <pkg.i2pd.mail pkg.i2pd.openpgp>',
      'Build-Profiles: <pkg.i2pd.openpgp>', 'i2pd-mail-openpgp has incorrect Build-Profiles' ],
    [ 'debian/control', 'Conflicts: i2pd-mail-openpgp', 'Breaks: i2pd-mail-openpgp',
      'i2pd-mail must conflict with i2pd-mail-openpgp' ],
    [ 'debian/control', 'Architecture: amd64 arm64', 'Architecture: any',
      'i2pd-mail-openpgp requires Architecture: amd64 arm64' ],
    [ 'debian/control', '${openpgp:Depends},', 'libgpgme11t64,',
      'i2pd-mail-openpgp has incorrect runtime dependencies' ],
    [ 'debian/control', 'gpg (>= 2.4.6)', 'gpg (>= 2.4.5)',
      'i2pd-mail-openpgp has incorrect runtime dependencies' ],
    [ 'debian/control', 'gpg-agent (>= 2.4.6)', 'gpg-agent',
      'i2pd-mail-openpgp has incorrect runtime dependencies' ],
    [ 'debian/control', 'gpg-agent (<< 3~)', 'gpg-agent (<< 4~)',
      'i2pd-mail-openpgp has incorrect runtime dependencies' ],
    [ 'debian/control', 'Suggests: i2pd (= ${binary:Version})', 'Suggests: i2pd',
      'i2pd-mail must suggest the matching router' ],
    [ 'debian/control', 'Build-Profiles: <pkg.i2pd.irc !pkg.i2pd.otr>',
      'Build-Profiles: <pkg.i2pd.irc>', 'i2pd-irc has incorrect Build-Profiles' ],
    [ 'debian/control', 'Conflicts: i2pd-irc-otr', 'Breaks: i2pd-irc-otr',
      'i2pd-irc must conflict with i2pd-irc-otr' ],
    [ 'debian/control', 'Suggests: apparmor, i2pd-tui',
      'Recommends: i2pd-mail', 'i2pd must not pull in a client or provider' ],
    [ 'debian/control', 'Suggests: apparmor, i2pd-tui',
      'Recommends: libgcrypt20', 'i2pd must not pull in a client or provider' ],
    [ 'debian/control', 'Suggests: apparmor, i2pd-tui',
      'Recommends: libgpgme11t64', 'i2pd must not pull in a client or provider' ],
    [ 'debian/control', 'Package: i2pd-tui',
      "Package: i2pd-tui\nBuild-Profiles: <pkg.i2pd.irc>",
      'i2pd-tui must be built with every profile' ],
    [ 'debian/control', "Package: i2pd-mail\nArchitecture: any",
      "Package: i2pd-mail\nArchitecture: all",
      'i2pd-mail requires Architecture: any' ],
    [ 'debian/tests/control', 'Depends: i2pd, i2pd-tui', 'Depends: @, i2pd-tui',
      'smoke must not require profile-only packages' ],
    [ 'debian/i2pd-irc-otr.install', 'usr/share/man/man1/i2pd-irc.1',
      'usr/lib/systemd/system/i2pd.service',
      'expected only the client binary, manual and NOTICE' ],
    [ 'debian/i2pd-mail.install', 'usr/bin/i2pd-mail', 'usr/bin/i2pd-irc',
      'expected only the client binary, manual and NOTICE' ],
    [ 'debian/i2pd-mail-openpgp.install', 'NOTICE usr/share/doc/i2pd-mail-openpgp',
      'NOTICE usr/share/doc/i2pd-mail',
      'expected only the client binary, manual and NOTICE' ],
    [ 'debian/i2pd.install', 'usr/share/man/man1/i2pd.1',
      "usr/share/man/man1/i2pd.1\nusr/share/man/man1/i2pd-mail.1",
      'optional clients need separate packages' ],
    [ 'debian/i2pd-tui.install', 'usr/bin/i2pd-tui',
      "usr/bin/i2pd-tui\nusr/bin/i2pd-irc",
      'optional clients need separate packages' ],
    [ 'debian/i2pd-tui.install',
      'usr/share/metainfo/openi2pd.metainfo.xml',
      'usr/share/metainfo/other.metainfo.xml',
      'missing required payload entry usr/share/metainfo/openi2pd.metainfo.xml' ],
    [ 'contrib/nix/openi2pd.nix', '".agents"', '".other"',
      'missing Nix package contract: ".git" ".agents" "AGENTS.md"' ],
    [ 'contrib/guix/openi2pd.scm', '".agents"', '".other"',
      'missing Guix package contract: ".git" ".agents" "AGENTS.md"' ],
    [ 'contrib/apparmor/usr.bin.i2pd-tui', 'owner @{HOME}/ r,',
      'owner @{HOME}/** rw,',
      'TUI profile must restrict home file access' ],
  )
{
    my ( $path, $old, $new, $diagnostic ) = @{$case};
    ( $exit_code, $stdout, $stderr ) = mutated_check(
        sub {
            my ($tree) = @_;
            my $text = read_file("$tree/$path");
            $text =~ s/\Q$old\E/$new/x or croak "missing fixture text in $path";
            write_file( $tree, $path, $text );
        }
    );
    is( $exit_code, 1, "$path rejects $new" );
    like( $stderr, literal_pattern($diagnostic), "$path reports $diagnostic" );
}

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/control");
        $text =~ s/^[ ]{15}dh-apparmor,\n//mx;
        write_file( $tree, 'debian/control', $text );
    }
);
is( $exit_code, 1, 'missing Build-Depends field exits 1' );
like(
    $stderr,
    literal_pattern('debian/control: Build-Depends missing dh-apparmor'),
    'control parser diagnoses missing AppArmor build dependency'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/control");
        my $pre =
          'Pre-Depends: ${misc:Pre-Depends}, init-system-helpers (>= 1.54~)';
        $text =~ s/\Q$pre\E/Pre-Depends: \${misc:Pre-Depends}, adduser/mx;
        write_file( $tree, 'debian/control', $text );
    }
);
is( $exit_code, 1, 'forbidden Pre-Depends adduser exits 1' );
like(
    $stderr,
    literal_pattern('Pre-Depends must not include adduser'),
    'control parser diagnoses adduser in Pre-Depends'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/changelog");
        $text =~ s/\Ai2pd[ ]\(1[.]2[.]3-1\)/i2pd (9.9.9-1)/mx;
        write_file( $tree, 'debian/changelog', $text );
    }
);
is( $exit_code, 1, 'Debian changelog version mismatch exits 1' );
like(
    $stderr,
    literal_pattern('debian/changelog: first entry version 9.9.9-1'),
    'changelog parser names the mismatched first entry'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/changelog");
        $text =~ s/Fri,[ ]10[ ]Jan[ ]2025/Tue, 10 Jan 2025/mx;
        write_file( $tree, 'debian/changelog', $text );
    }
);
is( $exit_code, 1, 'invalid top changelog weekday exits 1' );
like(
    $stderr,
    literal_pattern('top entry date is invalid: weekday'),
    'changelog parser validates actual calendar weekday'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/i2pd.install");
        $text .= "docs usr/share/doc/i2pd\n";
        write_file( $tree, 'debian/i2pd.install', $text );
    }
);
is( $exit_code, 1, 'unfiltered source docs install entry exits 1' );
like(
    $stderr,
    qr/unfiltered source tree docs must not be installed/,
    'install manifest parser rejects the source docs tree'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/rules");
        $text =~
          s/^\tdh_apparmor[ ]--profile-name=usr\.bin\.i2pd[ ]-pi2pd\n//mx;
        write_file( $tree, 'debian/rules', $text );
    }
);
is( $exit_code, 1, 'missing dh_apparmor rule exits 1' );
like(
    $stderr,
    literal_pattern('debian/rules: target override_dh_install does not run'),
    'rules parser diagnoses the missing AppArmor command'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree)  = @_;
        my $text    = read_file("$tree/debian/rules");
        my $install = "\tinstall -D -m 0644 debian/i2pd.tmpfiles \\\n"
          . "\t\tdebian/i2pd/usr/lib/tmpfiles.d/i2pd.conf";
        $text =~ s/^\Q$install\E$/\tdh_installtmpfiles/mx;
        write_file( $tree, 'debian/rules', $text );
    }
);
is( $exit_code, 1, 'Debian tmpfiles helper invocation exits 1' );
like(
    $stderr,
    literal_pattern(
        'override_dh_installtmpfiles must install the static policy directly'),
    'rules parser rejects dh_installtmpfiles helper'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/rules");
        $text =~ s/^\tdh_installsystemd$/\tdh_installsystemd --no-start/mx;
        write_file( $tree, 'debian/rules', $text );
    }
);
is( $exit_code, 1, 'Debian systemd --no-start exits 1' );
like(
    $stderr,
    literal_pattern('override_dh_installsystemd must not pass --no-start'),
    'rules parser rejects dh_installsystemd --no-start'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree)  = @_;
        my $text    = read_file("$tree/debian/rules");
        my $install = "\tinstall -D -m 0644 debian/i2pd.sysusers \\\n"
          . "\t\tdebian/i2pd/usr/lib/sysusers.d/i2pd.conf";
        $text =~ s/^\Q$install\E$/\tdh_installsysusers --name i2pd/mx;
        write_file( $tree, 'debian/rules', $text );
    }
);
is( $exit_code, 1, 'Debian sysusers helper invocation exits 1' );
like(
    $stderr,
    literal_pattern(
        'override_dh_installsysusers must install the static policy directly'),
    'rules parser rejects dh_installsysusers helper'
);

# AppArmor profile restrictions.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text =~
s/flags=\(attach_disconnected\)/flags=(complain,attach_disconnected)/mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor complain mode exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/apparmor/usr.bin.i2pd:',
        'complain mode is forbidden'
    ),
    'AppArmor parser diagnoses complain mode'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text =~
s/[ ][ ]\/etc\/i2pd\/\*\*[ ]r,\n/  \/etc\/i2pd\/** r,\n  \/** rw,\n/mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor global filesystem rule exits 1' );
like(
    $stderr,
    qr/global filesystem rule is forbidden/,
    'AppArmor parser diagnoses a global filesystem rule'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text =~
          s/^\s*\#include[ ]if[ ]exists[ ]<local\/usr[.]bin[.]i2pd>\n//mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor missing local include exits 1' );
like(
    $stderr,
    literal_pattern('missing #include if exists <local/usr.bin.i2pd>'),
    'AppArmor parser requires the local include'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text =~ s/\{usr\/,\}bin\/i2pd[ ]mixr,/{usr\/,\}bin\/i2pd mr,/mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor mr instead of mixr exits 1' );
like(
    $stderr,
    qr/must not use mr instead of mixr/,
    'AppArmor parser rejects mr for worker re-exec'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text =~
s/^[ ][ ]\#include[ ]<abstractions\/ssl_certs>\n/  #include <abstractions\/ssl_certs>\n  dontaudit \/etc\/shadow r,\n/mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor dontaudit rule exits 1' );
like(
    $stderr,
    literal_pattern(
        'permissive, unconfined_domain or dontaudit rule is forbidden'),
    'AppArmor parser rejects dontaudit rules'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd");
        $text .= "}\n";
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd', $text );
    }
);
is( $exit_code, 1, 'AppArmor unbalanced braces exit 1' );
like(
    $stderr,
    qr/profile braces are unbalanced/,
    'AppArmor parser rejects unbalanced braces'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/apparmor/usr.bin.i2pd-tui");
        $text =~ s/^[ ][ ]\/etc\/i2pd\/[ ]r,\n//mx;
        write_file( $tree, 'contrib/apparmor/usr.bin.i2pd-tui', $text );
    }
);
is( $exit_code, 1, 'TUI AppArmor missing config directory traversal exits 1' );
like(
    $stderr,
    literal_pattern('TUI profile missing required rule /etc/i2pd/ r'),
    'AppArmor parser requires TUI config directory traversal'
);

# RPM spec structure and immutable-system payload policy.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s/^Version:[ ]1[.]2[.]3$/Version: 9.9.9/mx;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'RPM version mismatch exits 1' );
like(
    $stderr,
    literal_pattern('contrib/rpm/i2pd.spec: Version must match version.h'),
    'RPM parser diagnoses version mismatch'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s{contrib/selinux/openi2pd[.]te}{contrib/selinux/missing.te}x;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'stable RPM source guard without SELinux policy exits 1' );
like(
    $stderr,
    literal_pattern(
'stable %prep must verify the source archive contains SELinux policy and documentation files'
    ),
    'RPM parser diagnoses a missing SELinux source guard'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s/^Requires\(postun\):[ ]libselinux-utils\n//mx;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'SELinux scriptlet without its runtime dependency exits 1' );
like(
    $stderr,
    literal_pattern(
        'SELinux subpackage missing Requires(postun): libselinux-utils'),
    'RPM parser checks the SELinux uninstall dependencies'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s/^%files\n/%files\n%dir %{_sharedstatedir}\/i2pd\n/mx;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'RPM /var payload exits 1' );
like(
    $stderr,
    literal_pattern('owns /var payload'),
    'RPM parser diagnoses a packaged /var payload'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s/^%\{_datadir\}\/metainfo\/openi2pd\.metainfo\.xml\n//mx;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'RPM missing AppStream metadata exits 1' );
like(
    $stderr,
    literal_pattern(
        'RPM must package desktop entry, AppStream metadata and scalable icon'
    ),
    'RPM parser requires the TUI AppStream metadata in %files'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/static/i2pd.spec");
        $text =~ s/^\t?License:[ ].*$/License: BSD-3-Clause/mx;
        write_file( $tree, 'contrib/static/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'static RPM flat license exits 1' );
like(
    $stderr,
    qr/static License must be the bundled aggregated expression/,
    'RPM parser diagnoses a flat static license expression'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd.spec");
        $text =~ s/^%post\n/%pre\nuseradd -r i2pd\n\n%post\n/mx;
        write_file( $tree, 'contrib/rpm/i2pd.spec', $text );
    }
);
is( $exit_code, 1, 'RPM useradd scriptlet exits 1' );
like(
    $stderr,
    qr/scriptlet must not create users or groups/,
    'RPM parser diagnoses user creation in a scriptlet'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/rpm/i2pd-git.spec");
        $text =~
          s/^Source0:[ ].*$/Source0: source.tar.gz\nSource1: source.sha256/mx;
        write_file( $tree, 'contrib/rpm/i2pd-git.spec', $text );
    }
);
is( $exit_code, 1, 'git RPM invented checksum exits 1' );
like(
    $stderr,
    literal_pattern(
        'git recipe must not declare Source1/source.sha256 checksum'),
    'git RPM parser rejects Source1 checksum metadata'
);

# Homebrew and OpenBSD structural checks.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/homebrew/Formula/openi2pd.rb");
        $text =~ s/\Q$SAMPLE_SHA\E/$NEW_SHA/x;
        write_file( $tree, 'contrib/homebrew/Formula/openi2pd.rb', $text );
    }
);
is( $exit_code, 1, 'Homebrew checksum mismatch exits 1' );
like(
    $stderr,
    literal_pattern('contrib/homebrew/Formula/openi2pd.rb: sha256'),
    'formula parser diagnoses checksum mismatch'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/homebrew/Formula/openi2pd.rb");
        $text =~ s/^[ ][ ]depends_on[ ]:linux\n//mx;
        write_file( $tree, 'contrib/homebrew/Formula/openi2pd.rb', $text );
    }
);
is( $exit_code, 1, 'Homebrew missing Linux-only dependency exits 1' );
like(
    $stderr,
    literal_pattern('must declare depends_on :linux'),
    'formula parser requires :linux'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openbsd/port/Makefile");
        $text =~ s/boost_json-mt[ ]//mx;
        write_file( $tree, 'contrib/openbsd/port/Makefile', $text );
    }
);
is( $exit_code, 1, 'OpenBSD WANTLIB missing library exits 1' );
like(
    $stderr,
    literal_pattern('WANTLIB missing boost_json-mt'),
    'OpenBSD Makefile parser diagnoses WANTLIB'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openbsd/port/PLIST");
        $text =~ s/^share\/examples\/etc\/i2pd\/i2pd\.conf\n//mx;
        write_file( $tree, 'contrib/openbsd/port/PLIST', $text );
    }
);
is( $exit_code, 1, 'OpenBSD missing sample mirror exits 1' );
like(
    $stderr,
    literal_pattern(
        'missing required payload entry share/examples/etc/i2pd/i2pd.conf'),
    'OpenBSD PLIST parser diagnoses missing sample mirror'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/openbsd/port/PLIST");
        $text =~ s/^share\/metainfo\/openi2pd\.metainfo\.xml\n//mx;
        write_file( $tree, 'contrib/openbsd/port/PLIST', $text );
    }
);
is( $exit_code, 1, 'OpenBSD PLIST missing AppStream metadata exits 1' );
like(
    $stderr,
    literal_pattern(
        'missing required payload entry share/metainfo/openi2pd.metainfo.xml'
    ),
    'OpenBSD PLIST parser requires the TUI AppStream metadata'
);

# Arch and Artix PKGBUILD/.SRCINFO metadata.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text =~ s/^pkgver=1[.]2[.]3$/pkgver=9.9.9/mx;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'Arch pkgver mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/arch/openi2pd/PKGBUILD: pkgver is 9.9.9, expected 1.2.3'),
    'PKGBUILD parser diagnoses pkgver mismatch'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text =~ s/^pkgrel=1$/pkgrel=0/mx;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'Arch pkgrel format error exits 1' );
like(
    $stderr,
    literal_pattern(
'contrib/arch/openi2pd/PKGBUILD: pkgrel \'0\' must be a positive integer'
    ),
    'PKGBUILD parser diagnoses pkgrel format'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text =~ s/^sha256sums=\('\Q$SAMPLE_SHA\E'\)$/sha256sums=('SKIP')/mx;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'Arch stable SKIP checksum exits 1' );
like(
    $stderr,
    qr/stable release sha256sums must not be SKIP/,
    'PKGBUILD parser rejects SKIP for stable releases'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        my $url =
'https://github.com/daviduhden/openi2pd/releases/download/v$pkgver/openi2pd-$pkgver-source.tar.gz';
        $text =~
          s{\Q$url\E}{https://example.invalid/openi2pd-\$pkgver-source.tar.gz}x;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'Arch stable source URL mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'source URL is ',
        'expected https://github.com/daviduhden'
    ),
    'PKGBUILD parser diagnoses the source URL'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd-git/PKGBUILD");
        $text =~ s/^sha256sums=\('SKIP'\)$/sha256sums=('$NEW_SHA')/mx;
        write_file( $tree, 'contrib/arch/openi2pd-git/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'Arch git invented checksum exits 1' );
like(
    $stderr,
    qr/VCS source checksum must be SKIP/,
    'PKGBUILD parser rejects invented VCS checksum'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/.SRCINFO");
        $text =~ s/^\tpkgver[ ]=[ ]1[.]2[.]3$/\tpkgver = 9.9.9/mx;
        write_file( $tree, 'contrib/arch/openi2pd/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'stale .SRCINFO pkgver exits 1' );
like(
    $stderr,
    literal_pattern('.SRCINFO: line 3: pkgver is 9.9.9, expected 1.2.3'),
    '.SRCINFO parser diagnoses stale pkgver'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/.SRCINFO");
        $text =~
s/^\tsource[ ]=[ ].*$/\tsource = https:\/\/github.com\/daviduhden\/openi2pd\/releases\/download\/v9.9.9\/openi2pd-9.9.9-source.tar.gz/mx;
        write_file( $tree, 'contrib/arch/openi2pd/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'stale .SRCINFO source exits 1' );
like(
    $stderr,
    literal_pattern( '.SRCINFO: line 9: source is ', 'expected' ),
    '.SRCINFO parser diagnoses stale source'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/.SRCINFO");
        $text =~
          s/^\tsha256sums[ ]=[ ]\Q$SAMPLE_SHA\E$/\tsha256sums = $NEW_SHA/mx;
        write_file( $tree, 'contrib/arch/openi2pd/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'stale .SRCINFO checksum exits 1' );
like(
    $stderr,
    qr/\.SRCINFO:[ ]line[ ]10:[ ]sha256sums[ ]is[ ]\Q$NEW_SHA\E/x,
    '.SRCINFO parser diagnoses stale checksum'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text .= "pkgver=1.2.3\n";
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'duplicate PKGBUILD field exits 1' );
like(
    $stderr,
    qr/duplicate pkgver assignment/,
    'PKGBUILD parser diagnoses duplicate assignment'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/artix/openi2pd-openrc/.SRCINFO");
        $text =~ s/^\tpkgver[ ]=[ ]1[.]2[.]3$/\tpkgver = 9.9.9/mx;
        write_file( $tree, 'contrib/artix/openi2pd-openrc/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'Artix init stale .SRCINFO exits 1' );
like(
    $stderr,
    literal_pattern('contrib/artix/openi2pd-openrc/.SRCINFO: line 3: pkgver'),
    'Artix .SRCINFO diagnostic names path, line and field'
);

# Documentation inventory, navigation and relative links.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        unlink "$tree/docs/packaging/DEBIAN.md" or die "remove doc: $!\n";
    }
);
is( $exit_code, 1, 'missing required packaging doc exits 1' );
like(
    $stderr,
    literal_pattern(
'docs/packaging/DEBIAN.md: missing required packaging documentation file'
    ),
    'documentation checker diagnoses missing required page'
);
like(
    $stderr,
    literal_pattern(
        'docs/mkdocs.yml:', 'docs/packaging/DEBIAN.md is missing'
    ),
    'navigation checker diagnoses missing nav target'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/docs/mkdocs.yml");
        $text =~ s/^[ ]{6}-[ ]FEDORA[.]md:[ ]packaging\/FEDORA[.]md\n//mx;
        write_file( $tree, 'docs/mkdocs.yml', $text );
    }
);
is( $exit_code, 1, 'unlisted packaging doc exits 1' );
like(
    $stderr,
    literal_pattern(
        'docs/packaging/FEDORA.md: packaging document is not listed'),
    'navigation checker diagnoses an unlisted packaging page'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        write_file( $tree, 'docs/packaging/ARCH.md',
            "# ARCH.md\n\nSee [missing](NOT-THERE.md).\n" );
    }
);
is( $exit_code, 1, 'broken packaging doc link exits 1' );
like(
    $stderr,
    literal_pattern(
        'docs/packaging/ARCH.md: relative link target NOT-THERE.md is missing'),
    'documentation checker diagnoses a broken relative link'
);

# License/notice paths and Python/inline interpreter prohibitions.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/i2pd.install");
        $text =~ s/^usr\/share\/doc\/i2pd\/NOTICE\n//mx;
        write_file( $tree, 'debian/i2pd.install', $text );
    }
);
is( $exit_code, 1, 'missing Debian NOTICE install entry exits 1' );
like(
    $stderr,
    literal_pattern('missing required payload entry usr/share/doc/i2pd/NOTICE'),
    'license/notice manifest validation names NOTICE'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        write_file( $tree, 'debian/helper.py', "print('fixture')\n" );
    }
);
is( $exit_code, 1, 'Python source in packaging tree exits 1' );
like(
    $stderr,
    literal_pattern('debian/helper.py: maintained Python source is forbidden'),
    'Python file scan diagnostics name the source'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/rules");
        $text .= "\noverride_dh_auto_test:\n\tperl -e 'print 1'\n";
        write_file( $tree, 'debian/rules', $text );
    }
);
is( $exit_code, 1, 'inline interpreter source exits 1' );
like(
    $stderr,
    literal_pattern(
        'debian/rules: line ',
        'inline interpreter source is forbidden'
    ),
    'inline interpreter scanner names path and line'
);

# Debian metadata, Arch debug split and TUI icon dependency contracts.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/control");
        $text =~
s/libboost-program-options-dev[ ]\(>=[ ]1[.]81\)/libboost-program-options-dev (>= 1.74)/mx;
        write_file( $tree, 'debian/control', $text );
    }
);
is( $exit_code, 1, 'stale Boost program_options floor exits 1' );
like(
    $stderr,
    literal_pattern(
        'Build-Depends missing libboost-program-options-dev (>= 1.81)'),
    'control parser diagnoses the Boost 1.81 package floor'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/control");
        $text =~
s/^Rules-Requires-Root:[ ]no$/Rules-Requires-Root: no\nTestsuite: autopkgtest/mx;
        write_file( $tree, 'debian/control', $text );
    }
);
is( $exit_code, 1, 'obsolete Testsuite control field exits 1' );
like(
    $stderr,
    qr/Testsuite field is obsolete/,
    'control parser rejects the obsolete Testsuite field'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/tests/control");
        $text =~ s/^Tests:[ ]smoke$/Tests: other/mx;
        write_file( $tree, 'debian/tests/control', $text );
    }
);
is( $exit_code, 1, 'missing DEP-8 smoke test exits 1' );
like(
    $stderr,
    literal_pattern('missing DEP-8 Tests: smoke stanza'),
    'tests/control parser requires the smoke stanza'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/changelog");
        my $signature =
          ' -- Fixture <fixture@example.invalid>  Fri, 10 Jan 2025';
        $text =~
s/^\Q$signature\E/ -- openi2pd maintainers <daviduhden\@users.noreply.github.com>  Fri, 10 Jan 2025/mx;
        write_file( $tree, 'debian/changelog', $text );
    }
);
is( $exit_code, 1, 'top changelog maintainer mismatch exits 1' );
like(
    $stderr,
    qr/first entry maintainer is/,
    'changelog parser compares the top trailer with Maintainer'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/debian/copyright");
        $text =~
s/License:[ ]Apache-2[.]0\n[ ]On[ ]Debian[ ]systems/License: MIT\n On Debian systems/mx;
        write_file( $tree, 'debian/copyright', $text );
    }
);
is( $exit_code, 1, 'missing Apache-2.0 license paragraph exits 1' );
like(
    $stderr,
    literal_pattern('missing stand-alone License: Apache-2.0 paragraph'),
    'copyright parser requires the Apache-2.0 stand-alone paragraph'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text =~ s/^options=\('!debug'\)\n//mx;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'missing PKGBUILD !debug option exits 1' );
like(
    $stderr,
    qr/options must disable the implicit debug package/,
    'PKGBUILD parser requires the non-debug split'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/PKGBUILD");
        $text =~
          s/^[ ][ ]depends=\('hicolor-icon-theme'\)$/  depends=('glibc')/mx;
        write_file( $tree, 'contrib/arch/openi2pd/PKGBUILD', $text );
    }
);
is( $exit_code, 1, 'missing TUI hicolor dependency exits 1' );
like(
    $stderr,
    literal_pattern('openi2pd-tui depends must include hicolor-icon-theme'),
    'PKGBUILD parser requires the TUI icon theme dependency'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/.SRCINFO");
        $text =~ s/^\toptions[ ]=[ ]!debug$/\toptions = strip/mx;
        write_file( $tree, 'contrib/arch/openi2pd/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'missing .SRCINFO !debug option exits 1' );
like(
    $stderr,
    literal_pattern('missing .SRCINFO options = !debug'),
    '.SRCINFO parser requires the non-debug split'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/arch/openi2pd/.SRCINFO");
        $text =~ s/^\tdepends[ ]=[ ]hicolor-icon-theme$/\tdepends = glibc/mx;
        write_file( $tree, 'contrib/arch/openi2pd/.SRCINFO', $text );
    }
);
is( $exit_code, 1, 'missing .SRCINFO TUI hicolor dependency exits 1' );
like(
    $stderr,
    literal_pattern(
        'openi2pd-tui .SRCINFO depends must include hicolor-icon-theme'),
    '.SRCINFO parser requires the TUI icon theme dependency'
);

# Gentoo overlay, Nix/NixOS and GNU Guix template contracts.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $old =
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild";
        my $new = "$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-9.9.9.ebuild";
        rename $old, $new or die "rename ebuild fixture: $!\n";
    }
);
is( $exit_code, 1, 'Gentoo ebuild filename version mismatch exits 1' );
like(
    $stderr,
    literal_pattern('openi2pd-1.2.3.ebuild: missing file'),
    'Gentoo checker requires the versioned ebuild filename'
);
like(
    $stderr,
    literal_pattern('unexpected versioned ebuild openi2pd-9.9.9.ebuild'),
    'Gentoo checker diagnoses an unexpected versioned ebuild'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text =~ s/^KEYWORDS=""$/KEYWORDS="amd64"/mx;
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo stable keyword claim exits 1' );
like(
    $stderr,
    literal_pattern('KEYWORDS=""'),
    'Gentoo checker requires an empty KEYWORDS value'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text =~ s/!net-vpn\/i2pd/net-vpn\/i2pd/mx;
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo missing upstream conflict exits 1' );
like(
    $stderr,
    literal_pattern('!net-vpn/i2pd'),
    'Gentoo checker requires the upstream i2pd blocker'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text =~
s/-DI2PD_SERVICE_MANAGER=\$\{service_manager\}/-DI2PD_SERVICE_MANAGER=systemd/mx;
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo one-service selection mutation exits 1' );
like(
    $stderr,
    literal_pattern('-DI2PD_SERVICE_MANAGER=${service_manager}'),
    'Gentoo checker requires the CMake Service selection'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        write_file( $tree, 'contrib/gentoo/Manifest', "DIST fixture\n" );
    }
);
is( $exit_code, 1, 'Gentoo checked-in Manifest exits 1' );
like(
    $stderr,
    literal_pattern(
'contrib/gentoo/Manifest: fabricated manifest, distinfo or lockfile is forbidden'
    ),
    'Gentoo checker rejects a checked-in Manifest'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text .= "SHA256=\"deadbeef\"\n";
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo invented checksum exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/gentoo/net-vpn/openi2pd/openi2pd-1.2.3.ebuild: line ',
        'embedded checksum metadata is forbidden'
    ),
    'Gentoo checker rejects embedded checksum metadata'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text .= "src_prepare() {\n\tmake install\n}\n";
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo GNU make invocation exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/gentoo/net-vpn/openi2pd/openi2pd-1.2.3.ebuild: line ',
        'GNU make invocation is forbidden'
    ),
    'Gentoo checker rejects GNU make calls'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file(
"$tree/contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild"
        );
        $text .= "python3 helper\n";
        write_file( $tree,
            "contrib/gentoo/net-vpn/openi2pd/openi2pd-$SAMPLE_VERSION.ebuild",
            $text );
    }
);
is( $exit_code, 1, 'Gentoo Python invocation exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/gentoo/net-vpn/openi2pd/openi2pd-1.2.3.ebuild: line ',
        'Python invocation is forbidden'
    ),
    'Gentoo checker rejects Python calls'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/openi2pd.nix");
        $text .= "  fetchurl = null;\n";
        write_file( $tree, 'contrib/nix/openi2pd.nix', $text );
    }
);
is( $exit_code, 1, 'Nix hidden fetch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/nix/openi2pd.nix: line ',
        'hidden network fetch or package download is forbidden'
    ),
    'Nix checker rejects fetcher calls'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/openi2pd.nix");
        $text =~ s/version[ ]\?[ ]"1[.]2[.]3"/version ? "9.9.9"/mx;
        write_file( $tree, 'contrib/nix/openi2pd.nix', $text );
    }
);
is( $exit_code, 1, 'Nix package version mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/nix/openi2pd.nix: version 9.9.9 does not match 1.2.3'),
    'Nix checker diagnoses version drift'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/openi2pd.nix");
        $text =~ s/^\s*"-DWITH_LIBRARY=OFF"\n//mx;
        write_file( $tree, 'contrib/nix/openi2pd.nix', $text );
    }
);
is( $exit_code, 1, 'Nix missing WITH_LIBRARY=OFF exits 1' );
like(
    $stderr,
    literal_pattern('Nix package contract: -DWITH_LIBRARY=OFF'),
    'Nix checker requires WITH_LIBRARY=OFF'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/openi2pd.nix");
        $text .= "  system = \"mkdir /etc/i2pd\";\n";
        write_file( $tree, 'contrib/nix/openi2pd.nix', $text );
    }
);
is( $exit_code, 1, 'Nix package /etc ownership exits 1' );
like(
    $stderr,
    literal_pattern(
'contrib/nix/openi2pd.nix: package expression must not own /etc or /var paths'
    ),
    'Nix checker rejects /etc and /var package paths'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        write_file( $tree, 'contrib/nix/flake.lock', "{}\n" );
    }
);
is( $exit_code, 1, 'Nix checked-in flake.lock exits 1' );
like(
    $stderr,
    literal_pattern(
'contrib/nix/flake.lock: fabricated manifest, distinfo or lockfile is forbidden'
    ),
    'Nix checker rejects a checked-in lockfile'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/openi2pd.nix");
        $text .= "  sha256 = \"0000\";\n";
        write_file( $tree, 'contrib/nix/openi2pd.nix', $text );
    }
);
is( $exit_code, 1, 'Nix invented fetch hash exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/nix/openi2pd.nix: line ',
        'embedded fetch hash is forbidden'
    ),
    'Nix checker rejects an embedded fetch hash'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/nixos-module.nix");
        $text =~ s/KillMode[ ]=[ ]"mixed";/KillMode = "control-group";/mx;
        write_file( $tree, 'contrib/nix/nixos-module.nix', $text );
    }
);
is( $exit_code, 1, 'NixOS module stop-mode mutation exits 1' );
like(
    $stderr,
    literal_pattern('NixOS module contract: KillMode = "mixed"'),
    'NixOS module checker requires KillMode=mixed'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/nix/nixos-module.nix");
        $text =~
          s/StateDirectoryMode[ ]=[ ]"0700";/StateDirectoryMode = "0755";/mx;
        write_file( $tree, 'contrib/nix/nixos-module.nix', $text );
    }
);
is( $exit_code, 1, 'NixOS module directory mode mutation exits 1' );
like(
    $stderr,
    literal_pattern('NixOS module contract: StateDirectoryMode = "0700"'),
    'NixOS module checker requires private state directories'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/guix/openi2pd.scm");
        $text =~ s/\(version[ ]"1[.]2[.]3"\)/(version "9.9.9")/mx;
        write_file( $tree, 'contrib/guix/openi2pd.scm', $text );
    }
);
is( $exit_code, 1, 'Guix package version mismatch exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/guix/openi2pd.scm: version 9.9.9 does not match 1.2.3'),
    'Guix checker diagnoses version drift'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/guix/openi2pd.scm");
        $text =~ s/"-GNinja"/"-GUnix Makefiles"/mx;
        write_file( $tree, 'contrib/guix/openi2pd.scm', $text );
    }
);
is( $exit_code, 1, 'Guix missing Ninja generator exits 1' );
like(
    $stderr,
    literal_pattern('Guix package contract: "-GNinja"'),
    'Guix checker requires the Ninja generator flag'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/guix/openi2pd.scm");
        $text .= "(sha256 (base32 \"abc\"))\n";
        write_file( $tree, 'contrib/guix/openi2pd.scm', $text );
    }
);
is( $exit_code, 1, 'Guix invented base32 hash exits 1' );
like(
    $stderr,
    literal_pattern(
        'contrib/guix/openi2pd.scm: line ',
        'embedded base32 origin hash is forbidden'
    ),
    'Guix checker rejects embedded base32 hashes'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/guix/openi2pd-service.scm");
        $text =~ s/\#:grace-period[ ]660/#:grace-period 30/mx;
        write_file( $tree, 'contrib/guix/openi2pd-service.scm', $text );
    }
);
is( $exit_code, 1, 'Guix service stop budget mutation exits 1' );
like(
    $stderr,
    literal_pattern('Guix service contract: #:grace-period 660'),
    'Guix checker requires the 660-second stop budget'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/contrib/guix/openi2pd-service.scm");
        $text =~ s/\#o700/#o755/gx;
        write_file( $tree, 'contrib/guix/openi2pd-service.scm', $text );
    }
);
is( $exit_code, 1, 'Guix service 0700 directory mode mutation exits 1' );
like(
    $stderr,
    literal_pattern('Guix service contract: #o700'),
    'Guix checker requires 0700 runtime directories'
);

# Static-only documentation contracts.
( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/docs/packaging/MACOS.md");
        $text =~
s/Build[ ]and[ ]runtime[ ]tests[ ]are[ ]pending/Build and runtime tests passed/x
          or die "missing pending platform status\n";
        write_file( $tree, 'docs/packaging/MACOS.md', $text );
    }
);
is( $exit_code, 1, 'experimental port relabeled as tested exits 1' );
like(
    $stderr,
    literal_pattern(
'docs/packaging/MACOS.md: missing static-only status: Build and runtime tests are pending'
    ),
    'portability notes must retain pending build and runtime evidence'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/docs/packaging/NIX.md");
        $text .= "\nvalidated by CI\n";
        write_file( $tree, 'docs/packaging/NIX.md', $text );
    }
);
is( $exit_code, 1, 'new packaging doc validation claim exits 1' );
like(
    $stderr,
    literal_pattern('docs/packaging/NIX.md: must not claim validated by CI'),
    'documentation checker rejects a validation claim'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/docs/packaging/NIX.md");
        $text =~ s/TimeoutStopSec=660/TimeoutStopSec=30/mx;
        write_file( $tree, 'docs/packaging/NIX.md', $text );
    }
);
is( $exit_code, 1, 'new packaging doc missing stop-budget token exits 1' );
like(
    $stderr,
    literal_pattern(
'docs/packaging/NIX.md: missing required packaging contract token: TimeoutStopSec=660'
    ),
    'documentation checker requires the Nix stop-budget token'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        my $text = read_file("$tree/docs/packaging/WINDOWS.md");
        $text =~ s/%APPDATA%/AppData/mx;
        write_file( $tree, 'docs/packaging/WINDOWS.md', $text );
    }
);
is( $exit_code, 1, 'Windows doc missing APPDATA token exits 1' );
like(
    $stderr,
    literal_pattern(
'docs/packaging/WINDOWS.md: missing required packaging contract token: %APPDATA%'
    ),
    'documentation checker requires the Windows APPDATA contract'
);

( $exit_code, $stdout, $stderr ) = mutated_check(
    sub {
        my ($tree) = @_;
        unlink "$tree/docs/packaging/GUIX.md" or die "remove Guix doc: $!\n";
    }
);
is( $exit_code, 1, 'missing new packaging doc exits 1' );
like(
    $stderr,
    literal_pattern(
        'docs/packaging/GUIX.md: missing required packaging documentation file'
    ),
    'documentation checker diagnoses a missing Guix page'
);

done_testing();

=head1 NAME

packaging-inventory.t - Test::More regressions for the packaging inventory checker

=head1 SYNOPSIS

    prove -v tools/tests/packaging-inventory.t

=head1 DESCRIPTION

Builds private temporary repository fixtures for
F<scripts/packaging/check-packaging-inventory.pl> and covers structured
Debian, RPM, Homebrew, OpenBSD, AppArmor, Arch/Artix, documentation,
version-parity, license-path and Python/inline-interpreter contracts.
Every negative case is a witnessed mutation of a passing fixture, and every
run asserts that the checker leaves the fixture tree unchanged.

=head1 OUTPUT AND EXIT STATUS

TAP output on STDOUT. Exits non-zero when an assertion fails. No network,
compiler, package manager, repository mutation or real package build is
performed.

=head1 DEPENDENCIES

Core Perl 5.16 modules: Errno, File::Basename, File::Path, File::Spec,
File::Temp, FindBin, IPC::Open3 and Test::More.

=head1 PORTABILITY

Fixtures are private temporary directories and paths are assembled with
File::Spec. The checker itself writes nothing.

=cut
