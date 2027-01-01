#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: update-packaging-metadata regression.
#
# Static fixture tests for tools/scripts/update-packaging-metadata.pl.
# The suite creates private temporary trees, runs the updater through the
# current Perl interpreter and never touches the repository, the network
# or a package manager.
#

use 5.016;
use strict;
use warnings;

use Errno          qw(EINTR);
use File::Basename qw(dirname);
use File::Path     qw(make_path);
use File::Spec;
use File::Temp qw(tempdir tempfile);
use FindBin    qw($Bin);
use IPC::Open3 qw(open3);
use Test::More;

my $script = File::Spec->rel2abs(
    File::Spec->catfile(
        $Bin, File::Spec->updir, 'scripts', 'update-packaging-metadata.pl'
    )
);
my $temporary = tempdir( CLEANUP => 1 );

my $SAMPLE_VERSION = '1.2.3';
my $NEW_VERSION    = '1.2.4';
my $SAMPLE_SHA     = '0123456789abcdef' x 4;
my $NEW_SHA        = 'fedcba9876543210' x 4;
my $DATE           = 'Fri Jan 10 2025';

sub write_file {
    my ( $path, $contents ) = @_;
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
      tempfile( 'metadata-out-XXXXXX', DIR => $temporary );
    my ( $err_handle, $err_path ) =
      tempfile( 'metadata-err-XXXXXX', DIR => $temporary );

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

sub make_formula {
    my ( $version, $checksum, $marker ) = @_;
    $marker //= 'fixture';
    return <<"FORMULA";
# $marker formula
class Openi2pd < Formula
  desc "Fixture"
  homepage "https://example.invalid/openi2pd"
  url "https://github.com/daviduhden/openi2pd/releases/download/v${version}/openi2pd-${version}-source.tar.gz"
  sha256 "${checksum}"
  version "${version}"
  license "BSD-3-Clause"
end
FORMULA
}

sub make_pkgbuild_stable {
    my ( $pkgname, $version, $checksum, $marker ) = @_;
    $marker //= 'stable';
    return <<"PKGBUILD";
# $marker PKGBUILD
pkgname=$pkgname
pkgver=$version
pkgrel=1
pkgdesc="openi2pd fixture"
arch=('x86_64')
url="https://github.com/daviduhden/openi2pd"
license=('BSD-3-Clause')
depends=('openssl')
source=("https://github.com/daviduhden/openi2pd/releases/download/v\$pkgver/openi2pd-\$pkgver-source.tar.gz")
sha256sums=('$checksum')
backup=('etc/i2pd/i2pd.conf')

build() {
  cmake -S build -B build -G Ninja
  cmake --build build
}

package() {
  DESTDIR="\$pkgdir" cmake --install build
  depends=("\${pkgname}=\${pkgver}-\${pkgrel}")
  provides=("\${pkgname}=\${pkgver}")
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
  install -Dm0644 NOTICE "\$pkgdir/usr/share/licenses/\$pkgname/NOTICE"
  install -Dm0644 tools/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.i2pd-tools"
  install -Dm0644 docs/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.docs"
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
\tsource = https://github.com/daviduhden/openi2pd/releases/download/v$version/openi2pd-$version-source.tar.gz
\tsha256sums = $checksum
\tdepends = $pkgname=$version-1
\tprovides = $pkgname=$version
pkgname = $pkgname
SRCINFO
}

sub make_pkgbuild_git {
    my ( $pkgname, $version ) = @_;
    return <<"PKGBUILD";
# git PKGBUILD
pkgname=$pkgname
pkgver=$version
pkgrel=1
pkgdesc="openi2pd git fixture"
arch=('x86_64')
url="https://github.com/daviduhden/openi2pd"
license=('BSD-3-Clause')
depends=('git')
source=("git+https://github.com/daviduhden/openi2pd.git#branch=main")
sha256sums=('SKIP')
backup=('etc/i2pd/i2pd.conf')

package() {
  DESTDIR="\$pkgdir" cmake --install build
  depends=("\${pkgname}=\${pkgver}-\${pkgrel}")
  provides=("\${pkgname}=\${pkgver}")
  install -Dm0644 LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE"
  install -Dm0644 NOTICE "\$pkgdir/usr/share/licenses/\$pkgname/NOTICE"
  install -Dm0644 tools/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.i2pd-tools"
  install -Dm0644 docs/LICENSE "\$pkgdir/usr/share/licenses/\$pkgname/LICENSE.docs"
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
\tsource = git+https://github.com/daviduhden/openi2pd.git#branch=main
\tsha256sums = SKIP
\tdepends = $pkgname=$version-1
\tprovides = $pkgname=$version
pkgname = $pkgname
SRCINFO
}

sub make_pkgbuild_init {
    my ( $pkgname, $version ) = @_;
    return <<"PKGBUILD";
# init PKGBUILD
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
    my ( $version, $checksum, $published ) = @_;
    $published //= $version;
    my $tree     = tempdir( DIR => $temporary );
    my $tap_root = tempdir( DIR => $temporary );
    my $tap_path = File::Spec->catfile( $tap_root, 'Formula', 'openi2pd.rb' );
    my ( $major, $minor, $micro ) = split /\./x, $version, 3;
    my $android_base = $major * 1_000_000 + $minor * 10_000 + $micro * 100;

    my $formula     = make_formula( $published, $checksum, 'fixture' );
    my $tap_formula = make_formula( $published, $checksum, 'tap copy' );
    write_file( "$tree/contrib/homebrew/Formula/openi2pd.rb", $formula );
    write_file( $tap_path,                                    $tap_formula );

    write_file( "$tree/libi2pd/version.h", <<"HEADER" );
#ifndef _VERSION_H_
#define _VERSION_H_
#define I2PD_VERSION_MAJOR $major
#define I2PD_VERSION_MINOR $minor
#define I2PD_VERSION_MICRO $micro
#define I2PD_VERSION_PATCH 7
#define I2PD_VERSION MAKE_VERSION (I2PD_VERSION_MAJOR, I2PD_VERSION_MINOR, I2PD_VERSION_MICRO)
#define I2PD_PRODUCT_DISPLAY_NAME "OpenI2Pd"
#define I2PD_PRODUCT_IDENTIFIER "openi2pd"
#define I2PD_PRODUCT_VERSION I2PD_VERSION
#define I2P_VERSION_MAJOR 0
#define I2P_VERSION_MINOR 9
#define I2P_VERSION_MICRO 70
#endif
HEADER

    write_file( "$tree/contrib/rpm/i2pd.spec", <<"SPEC" );
Name:          i2pd
Version:       $version
Release:       1%{?dist}
Source0:       https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz

%changelog
* Wed Jan 08 2025 openi2pd maintainers <daviduhden\@users.noreply.github.com> - $version-1
- Original fixture entry.

* Tue Jan 07 2025 openi2pd maintainers <daviduhden\@users.noreply.github.com> - 0.9.0-1
- Historical fixture entry.
SPEC

    write_file( "$tree/contrib/rpm/i2pd-git.spec", <<"GITSPEC" );
Name:          i2pd-git
Version:       $version
Release:       git%{git_hash}%{?dist}
Source0:       https://github.com/daviduhden/openi2pd/archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz

%changelog
* Wed Jan 08 2025 openi2pd maintainers <daviduhden\@users.noreply.github.com> - $version-1
- Original fixture entry.

* Tue Jan 07 2025 openi2pd maintainers <daviduhden\@users.noreply.github.com> - 0.9.0-1
- Historical fixture entry.
GITSPEC

    write_file( "$tree/contrib/rpm/source.sha256",
        "$checksum  openi2pd-$published-source.tar.gz\n" );

    write_file( "$tree/contrib/openbsd/port/Makefile", <<"PORT" );
GH_ACCOUNT = daviduhden
GH_PROJECT = openi2pd
GH_TAGNAME = v$version
DISTNAME = openi2pd-\${GH_TAGNAME:S/^v//}
PORT

    for my $page (qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools)) {
        ( my $upper = uc $page ) =~ s/[^A-Z0-9]/_/gx;
        write_file( "$tree/man/$page.1", <<"MAN" );
.\\" fixture
.Dd January 8, 2025
.Dt $upper 1
.Os OpenI2Pd $version
.Sh NAME
.Nm $page
MAN
    }
    write_file( "$tree/man/keygen.1", ".so man1/openi2pd-tools.1\n" );

    write_file( "$tree/tools/scripts/i2pdctl", <<"CTL" );
#!/usr/bin/env perl
use strict;
use warnings;
my \$VERSION = '$version';
CTL

    write_file( "$tree/debian/changelog", <<"CHANGELOG" );
i2pd ($version-1) unstable; urgency=medium

  * Fixture release.

 -- openi2pd maintainers <daviduhden\@users.noreply.github.com>  Wed, 08 Jan 2025 00:00:00 +0000

i2pd (0.9.0-1) unstable; urgency=medium

  * Historical fixture.

 -- openi2pd maintainers <daviduhden\@users.noreply.github.com>  Tue, 07 Jan 2025 00:00:00 +0000
CHANGELOG

    write_file( "$tree/android/app/build.gradle", <<"GRADLE" );
android {
    defaultConfig {
        versionCode $android_base
        versionName "$version"
    }
}
def i2pdBaseVersionCode = $android_base
GRADLE

    write_file(
        "$tree/contrib/arch/openi2pd/PKGBUILD",
        make_pkgbuild_stable(
            'openi2pd', $published, $checksum, 'arch stable'
        )
    );
    write_file( "$tree/contrib/arch/openi2pd/.SRCINFO",
        make_srcinfo_stable( 'openi2pd', $published, $checksum ) );
    write_file(
        "$tree/contrib/arch/openi2pd-git/PKGBUILD",
        make_pkgbuild_git( 'openi2pd-git', $published )
    );
    write_file(
        "$tree/contrib/arch/openi2pd-git/.SRCINFO",
        make_srcinfo_git( 'openi2pd-git', $published )
    );
    write_file( "$tree/contrib/artix/openi2pd/PKGBUILD",
        make_pkgbuild_stable( 'openi2pd', $published, $checksum, 'artix base' )
    );
    write_file( "$tree/contrib/artix/openi2pd/.SRCINFO",
        make_srcinfo_stable( 'openi2pd', $published, $checksum ) );
    write_file(
        "$tree/contrib/artix/openi2pd-openrc/PKGBUILD",
        make_pkgbuild_init( 'openi2pd-openrc', $published )
    );
    write_file(
        "$tree/contrib/artix/openi2pd-openrc/.SRCINFO",
        make_srcinfo_init( 'openi2pd-openrc', $published )
    );

    write_file( "$tree/contrib/static/i2pd.spec", <<'STATIC' );
Name: i2pd
Version:        %{ver}
Release:        %{rel}
STATIC

    write_file( "$tree/CHANGELOG.md", "historical-changelog-marker\n" );
    write_file( "$tree/docs/release/1.2.3-readiness.md",
        "historical-release-marker\n" );
    write_file( "$tree/contrib/static/unrelated.txt",
        "unrelated-static-marker\n" );

    return {
        tree => $tree,
        tap  => $tap_path,
    };
}

my ( $code, $out, $err );

# Help and argument contracts.
( $code, $out, $err ) = invoke('--help');
is( $code, 0, '--help exits 0' );
like(
    $out,
    qr/update-packaging-metadata[.]pl/x,
    '--help prints usage to stdout'
);
is( $err, '', '--help writes no stderr' );

( $code, $out, $err ) = invoke('--definitely-unknown');
is( $code, 2,  'unknown option exits 2' );
is( $out,  '', 'unknown option prints no stdout' );
like( $err, qr/invalid arguments/, 'unknown option reports stderr usage' );

( $code, $out, $err ) =
  invoke( '--check', '--tree', $temporary, '--version', '1.2' );
is( $code, 2, 'malformed --version exits 2' );
like( $err, qr/--version/x, 'malformed version diagnostic names option' );

( $code, $out, $err ) =
  invoke( '--check', '--tree', $temporary, '--source-sha256', 'not-hex' );
is( $code, 2, 'malformed checksum exits 2' );
like( $err, qr/--source-sha256/x,
    'malformed checksum diagnostic names option' );

my $first = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $published_digest =
  'c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3';
my $transition = make_fixture( '4.2.0', $published_digest, '4.1.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $transition->{tree},
    '--version', '4.2.0', '--tap-formula', $transition->{tap} );
is( $code, 0, 'candidate permits only the verified predecessor archive' );
( $code, $out, $err ) = invoke( '--write', '--tree', $transition->{tree},
    '--version', '4.2.0', '--source-sha256', $published_digest );
is( $code, 1, 'cannot relabel the old digest' );
like(
    $err,
    qr/cannot[ ]reuse[ ]the[ ]4[.]1[.]0[ ]source[ ]digest/x,
    'digest refusal'
);
is(
    read_file("$transition->{tree}/contrib/rpm/source.sha256"),
    "$published_digest  openi2pd-4.1.0-source.tar.gz\n",
    'refused write preserves predecessor manifest'
);
my $unknown = make_fixture( '4.2.0', $NEW_SHA, '4.1.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $unknown->{tree} );
is( $code, 1, 'unknown digest cannot authorize a version gap' );
like( $err, qr/expected[ ]openi2pd-4[.]2[.]0-source/x, 'archive mismatch' );

my $published_420 =
  '23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1';
my $transition_43 = make_fixture( '4.3.0', $published_420, '4.2.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $transition_43->{tree},
    '--version', '4.3.0', '--tap-formula', $transition_43->{tap} );
is( $code, 0, '4.3 candidate permits only the verified 4.2 archive' );
( $code, $out, $err ) = invoke( '--write', '--tree', $transition_43->{tree},
    '--version', '4.3.0', '--source-sha256', $published_420 );
is( $code, 1, 'cannot relabel the 4.2 digest for 4.3' );
like(
    $err,
    qr/cannot[ ]reuse[ ]the[ ]4[.]2[.]0[ ]source[ ]digest/x,
    '4.3 digest refusal'
);
is(
    read_file("$transition_43->{tree}/contrib/rpm/source.sha256"),
    "$published_420  openi2pd-4.2.0-source.tar.gz\n",
    'refused 4.3 write preserves predecessor manifest'
);
my $unknown_43 = make_fixture( '4.3.0', $NEW_SHA, '4.2.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $unknown_43->{tree} );
is( $code, 1, '4.3 unknown digest cannot authorize a version gap' );
like( $err, qr/expected[ ]openi2pd-4[.]3[.]0-source/x,
    '4.3 archive mismatch' );
my $published_430 =
  'bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a';
my $transition_431 = make_fixture( '4.3.1', $published_430, '4.3.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $transition_431->{tree},
    '--version', '4.3.1', '--tap-formula', $transition_431->{tap} );
is( $code, 0, '4.3.1 candidate permits only the verified 4.3.0 archive' );
( $code, $out, $err ) = invoke( '--write', '--tree', $transition_431->{tree},
    '--version', '4.3.1', '--source-sha256', $published_430 );
is( $code, 1, 'cannot relabel the 4.3.0 digest for 4.3.1' );
like(
    $err,
    qr/cannot[ ]reuse[ ]the[ ]4[.]3[.]0[ ]source[ ]digest/x,
    '4.3.1 digest refusal'
);
is(
    read_file("$transition_431->{tree}/contrib/rpm/source.sha256"),
    "$published_430  openi2pd-4.3.0-source.tar.gz\n",
    'refused 4.3.1 write preserves predecessor manifest'
);
my $unknown_431 = make_fixture( '4.3.1', $NEW_SHA, '4.3.0' );
( $code, $out, $err ) = invoke( '--check', '--tree', $unknown_431->{tree} );
is( $code, 1, '4.3.1 unknown digest cannot authorize a version gap' );
like( $err, qr/expected[ ]openi2pd-4[.]3[.]1-source/x,
    '4.3.1 archive mismatch' );
my $first_formula = "$first->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $first_rpm     = "$first->{tree}/contrib/rpm/i2pd.spec";
my $first_header  = "$first->{tree}/libi2pd/version.h";

( $code, $out, $err ) =
  invoke( '--write', '--tree', $first->{tree} );
is( $code, 2, '--write without required operands exits 2' );
like(
    $err,
    qr/--write[ ]requires[ ]--version/x,
    'missing write version reported'
);

( $code, $out, $err ) =
  invoke( '--check', '--tree', "$temporary/missing-tree" );
is( $code, 2, 'missing tree exits 2' );

( $code, $out, $err ) =
  invoke( '--check', '--tree', $first->{tree} );
is( $code, 0, 'consistency check succeeds on matching fixture' );
like( $out, qr/consistent/, 'check prints consistency summary' );
is( $err, '', 'successful check writes no diagnostics' );

my $snapshot_formula = read_file($first_formula);
my $snapshot_rpm     = read_file($first_rpm);
my $snapshot_header  = read_file($first_header);
my $snapshot_tap     = read_file( $first->{tap} );
( $code, $out, $err ) = invoke(
    '--check',       '--tree',          $first->{tree}, '--version',
    $SAMPLE_VERSION, '--source-sha256', $SAMPLE_SHA,    '--tap-formula',
    $first->{tap}
);
is( $code, 0,  'check accepts matching version, checksum and tap formula' );
is( $err,  '', 'matching check emits no stderr' );
is( read_file($first_formula),
    $snapshot_formula, 'check leaves formula unchanged' );
is( read_file($first_rpm), $snapshot_rpm, 'check leaves RPM spec unchanged' );
is( read_file($first_header),
    $snapshot_header, 'check leaves version header unchanged' );
is( read_file( $first->{tap} ),
    $snapshot_tap, 'check leaves tap formula unchanged' );

( $code, $out, $err ) =
  invoke( '--check', '--tree', $first->{tree}, '--version', '9.9.9' );
is( $code, 1, 'version mismatch exits 1' );
like( $err, qr/libi2pd\/version[.]h/x,
    'version mismatch diagnostic names version header' );
is( read_file($first_header),
    $snapshot_header, 'mismatched check leaves version header unchanged' );

( $code, $out, $err ) =
  invoke( '--check', '--tree', $first->{tree}, '--source-sha256', $NEW_SHA );
is( $code, 1, 'checksum mismatch exits 1' );
like(
    $err,
    qr/contrib\/homebrew\/Formula\/openi2pd[.]rb/x,
    'checksum mismatch diagnostic names formula'
);
like(
    $err,
    qr/contrib\/rpm\/source[.]sha256/x,
    'checksum mismatch diagnostic names checksum file'
);
is( read_file($first_formula),
    $snapshot_formula, 'checksum mismatch check leaves formula unchanged' );

my $formula_mismatch = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $formula_mismatch_path =
  "$formula_mismatch->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $changed_formula = make_formula( $SAMPLE_VERSION, $NEW_SHA, 'fixture' );
write_file( $formula_mismatch_path, $changed_formula );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $formula_mismatch->{tree} );
is( $code, 1, 'formula checksum mismatch exits 1' );
like(
    $err,
    qr/contrib\/homebrew\/Formula\/openi2pd[.]rb/x,
    'formula mismatch names formula'
);
like( $err, qr/sha256 is/, 'formula mismatch explains checksum value' );
is( read_file($formula_mismatch_path),
    $changed_formula,
    'formula mismatch check does not mutate the old formula' );

my $tap_mismatch      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $tap_mismatch_path = $tap_mismatch->{tap};
my $changed_tap       = make_formula( $NEW_VERSION, $SAMPLE_SHA, 'tap copy' );
write_file( $tap_mismatch_path, $changed_tap );
( $code, $out, $err ) = invoke( '--check', '--tree', $tap_mismatch->{tree},
    '--tap-formula', $tap_mismatch_path );
is( $code, 1, 'tap formula mismatch exits 1' );
like( $err, qr/openi2pd[.]rb/x, 'tap mismatch names formula path' );
is( read_file($tap_mismatch_path),
    $changed_tap, 'tap mismatch check leaves tap formula unchanged' );

my $strict_header      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $strict_header_path = "$strict_header->{tree}/libi2pd/version.h";
my $strict_text        = read_file($strict_header_path);
$strict_text =~
  s/^\#define[ ]I2PD_VERSION_MINOR[ ]2$/#define I2PD_VERSION_MINOR 02/xm;
write_file( $strict_header_path, $strict_text );
( $code, $out, $err ) = invoke( '--check', '--tree', $strict_header->{tree} );
is( $code, 1, 'leading-zero version header exits 1' );
like( $err, qr/libi2pd\/version[.]h/x,
    'strict header failure names version header' );

my $duplicate_header      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $duplicate_header_path = "$duplicate_header->{tree}/libi2pd/version.h";
my $duplicate_text        = read_file($duplicate_header_path);
$duplicate_text .= "#define I2PD_VERSION_MAJOR 1\n";
write_file( $duplicate_header_path, $duplicate_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $duplicate_header->{tree} );
is( $code, 1, 'duplicate version header declaration exits 1' );
like(
    $err,
    qr/duplicate product MAJOR/,
    'duplicate header diagnostic identifies field'
);

my $metadata_mismatch = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $debian_path       = "$metadata_mismatch->{tree}/debian/changelog";
my $debian_text       = read_file($debian_path);
$debian_text =~ s/\Ai2pd[ ]\(1[.]2[.]3-1\)/i2pd (9.9.9-1)/x;
write_file( $debian_path, $debian_text );
my $android_path = "$metadata_mismatch->{tree}/android/app/build.gradle";
my $android_text = read_file($android_path);
$android_text =~ s/versionName[ ]"1[.]2[.]3"/versionName "9.9.9"/x;
write_file( $android_path, $android_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $metadata_mismatch->{tree} );
is( $code, 1, 'check reports Debian and Android version mismatches' );
like( $err, qr/debian\/changelog/x, 'Debian mismatch is diagnosed' );
like( $err, qr/android\/app\/build[.]gradle/x,
    'Android mismatch is diagnosed' );

# Write path: create a missing source.sha256 and update the tap copy.
my $write_fixture       = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $write_tree          = $write_fixture->{tree};
my $write_tap           = $write_fixture->{tap};
my $write_formula       = "$write_tree/contrib/homebrew/Formula/openi2pd.rb";
my $write_rpm           = "$write_tree/contrib/rpm/i2pd.spec";
my $write_git_rpm       = "$write_tree/contrib/rpm/i2pd-git.spec";
my $write_source_sha    = "$write_tree/contrib/rpm/source.sha256";
my $write_openbsd       = "$write_tree/contrib/openbsd/port/Makefile";
my $write_ctl           = "$write_tree/tools/scripts/i2pdctl";
my $write_header        = "$write_tree/libi2pd/version.h";
my $static_path         = "$write_tree/contrib/static/i2pd.spec";
my $unrelated_doc       = "$write_tree/docs/release/1.2.3-readiness.md";
my $unrelated_changelog = "$write_tree/CHANGELOG.md";
my $alias_man           = "$write_tree/man/keygen.1";

my $static_before = read_file($static_path);
my $debian_before = read_file( $debian_path = "$write_tree/debian/changelog" );
my $android_before =
  read_file( $android_path = "$write_tree/android/app/build.gradle" );
my $doc_before       = read_file($unrelated_doc);
my $changelog_before = read_file($unrelated_changelog);
my $alias_before     = read_file($alias_man);

unlink $write_source_sha or die "remove source.sha256: $!\n";
if ( $^O ne 'MSWin32' ) {
    chmod 0640, $write_formula or die "chmod formula fixture: $!\n";
}

( $code, $out, $err ) = invoke(
    '--write',    '--tree',          $write_tree, '--version',
    $NEW_VERSION, '--source-sha256', $NEW_SHA,    '--changelog-date',
    $DATE,        '--tap-formula',   $write_tap
);
is( $code, 0,  'write succeeds on valid fixture' );
is( $err,  '', 'write success emits no stderr' );
like( $out, qr/target[ ]version[ ]1[.]2[.]4/x, 'write prints summary' );

my $new_header = read_file($write_header);
like( $new_header, qr/^\#define[ ]I2PD_VERSION_MAJOR[ ]1$/xm, 'major updated' );
like( $new_header, qr/^\#define[ ]I2PD_VERSION_MINOR[ ]2$/xm, 'minor updated' );
like( $new_header, qr/^\#define[ ]I2PD_VERSION_MICRO[ ]4$/xm, 'micro updated' );
like(
    $new_header,
    qr/^\#define[ ]I2PD_VERSION_PATCH[ ]7$/xm,
    'product patch line untouched'
);
like(
    $new_header,
    qr/^\#define[ ]I2P_VERSION_MICRO[ ]70$/xm,
    'I2P wire version untouched'
);
unlike( $new_header, qr/1[.]2[.]3/x,
    'old product version removed from header' );
like(
    $new_header,
    qr/^\#define[ ]I2PD_PRODUCT_DISPLAY_NAME[ ]"OpenI2Pd"$/xm,
    'product display name untouched'
);
like(
    $new_header,
    qr/^\#define[ ]I2PD_PRODUCT_IDENTIFIER[ ]"openi2pd"$/xm,
    'product identifier untouched'
);
like(
    $new_header,
    qr/^\#define[ ]I2PD_PRODUCT_VERSION[ ]I2PD_VERSION$/xm,
    'product version alias untouched'
);
my $repository_url = 'https://github.com/daviduhden/openi2pd';
my $releases_url   = "$repository_url/releases/download";
my $rpm_source     = 'v%{version}/openi2pd-%{version}-source.tar.gz';
my $git_source     = 'archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz';
my $release_url    = "$releases_url/v1.2.4/openi2pd-1.2.4-source.tar.gz";
my $release_author =
  'openi2pd maintainers <daviduhden@users.noreply.github.com>';
my $release_entry = "* Fri Jan 10 2025 $release_author - $NEW_VERSION-1";
my $pkg_template  = $releases_url . '/v$pkgver/openi2pd-$pkgver-source.tar.gz';
my $new_rpm       = read_file($write_rpm);
like( $new_rpm, qr/^Version:[ \t]+1[.]2[.]4$/xm, 'RPM version updated' );
like(
    $new_rpm,
    qr{^Source0:\s+\Q$releases_url/$rpm_source\E$}mx,
    'RPM Source0 uses release source template'
);
like( $new_rpm, qr/^\Q$release_entry\E$/mx,
    'RPM changelog prepends the dated release entry' );
like(
    $new_rpm,
    qr/^-[ ]Release[ ]1[.]2[.]4[.]$/xm,
    'RPM changelog entry records release'
);
like(
    $new_rpm,
    qr/^\*[ ]Wed[ ]Jan[ ]08[ ]2025[ ].*[ ]-[ ]1[.]2[.]3-1$/xm,
    'RPM retains previous release header'
);
like(
    $new_rpm,
    qr/^-[ ]Historical[ ]fixture[ ]entry[.]$/xm,
    'RPM retains historical changelog body'
);
like(
    $new_rpm,
    qr/^\*[ ]Tue[ ]Jan[ ]07[ ]2025[ ].*[ ]-[ ]0[.]9[.]0-1$/xm,
    'RPM retains oldest changelog entry'
);

my $new_git_rpm = read_file($write_git_rpm);
like( $new_git_rpm, qr/^Version:[ \t]+1[.]2[.]4$/xm,
    'git RPM version updated' );
like(
    $new_git_rpm,
    qr{^Source0:\s+\Q$repository_url/$git_source\E$}mx,
    'git RPM Source0 keeps main SHA template'
);
like( $new_git_rpm, qr/1[.]2[.]4-1$/xm,
    'git RPM changelog includes target release' );

is(
    read_file($write_source_sha),
    "$NEW_SHA  openi2pd-1.2.4-source.tar.gz\n",
    'write creates source.sha256 with supplied checksum'
);

my $new_formula = read_file($write_formula);
like( $new_formula, qr{url[ ]"\Q$release_url\E"}x, 'formula URL updated' );
like( $new_formula, qr/sha256[ ]"\Q$NEW_SHA\E"/x,  'formula checksum updated' );
like(
    $new_formula,
    qr/version[ ]"1[.]2[.]4"/x,
    'optional formula version updated'
);

my $new_tap = read_file($write_tap);
is(
    $new_tap,
    make_formula( $NEW_VERSION, $NEW_SHA, 'tap copy' ),
    'tap formula updated to the same release'
);

like(
    read_file($write_openbsd),
    qr/^GH_TAGNAME[ ]=[ ]v1[.]2[.]4$/xm,
    'OpenBSD tag updated'
);

for my $page (qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools)) {
    my $manual = read_file("$write_tree/man/$page.1");
    like( $manual, qr/^\.Os[ ]OpenI2Pd[ ]1[.]2[.]4$/xm,
        "$page manual updated" );
    like( $manual, qr/^\.Dd[ ]January[ ]8,[ ]2025$/xm, "$page .Dd preserved" );
}

like(
    read_file($write_ctl),
    qr/^my[ ]\$VERSION[ ]=[ ]'1[.]2[.]4';$/xm,
    'i2pdctl version updated'
);

my $write_arch_pkg       = "$write_tree/contrib/arch/openi2pd/PKGBUILD";
my $write_arch_src       = "$write_tree/contrib/arch/openi2pd/.SRCINFO";
my $write_arch_git_pkg   = "$write_tree/contrib/arch/openi2pd-git/PKGBUILD";
my $write_arch_git_src   = "$write_tree/contrib/arch/openi2pd-git/.SRCINFO";
my $write_artix_base_pkg = "$write_tree/contrib/artix/openi2pd/PKGBUILD";
my $write_artix_base_src = "$write_tree/contrib/artix/openi2pd/.SRCINFO";
my $write_artix_init_pkg = "$write_tree/contrib/artix/openi2pd-openrc/PKGBUILD";
my $write_artix_init_src = "$write_tree/contrib/artix/openi2pd-openrc/.SRCINFO";

like( read_file($write_arch_pkg),
    qr/^pkgver=1[.]2[.]4$/xm, 'Arch PKGBUILD pkgver updated' );
like(
    read_file($write_arch_pkg),
    qr/^sha256sums=\('\Q$NEW_SHA\E'\)$/xm,
    'Arch PKGBUILD sha256sums updated'
);
like(
    read_file($write_arch_pkg),
    qr{source=\("\Q$pkg_template\E"\)}x,
    'Arch PKGBUILD release source template preserved'
);
like(
    read_file($write_arch_src),
    qr/^\tpkgver[ ]=[ ]1[.]2[.]4$/xm,
    'Arch .SRCINFO pkgver updated'
);
like(
    read_file($write_arch_src),
    qr{^\tsource[ ]=[ ]\Q$release_url\E$}mx,
    'Arch .SRCINFO source updated'
);
like(
    read_file($write_arch_src),
    qr/^\tsha256sums[ ]=[ ]\Q$NEW_SHA\E$/xm,
    'Arch .SRCINFO checksum updated'
);
like(
    read_file($write_arch_src),
    qr/^\tdepends[ ]=[ ]openi2pd=1[.]2[.]4-1$/xm,
    'Arch .SRCINFO versioned dependency updated'
);
like(
    read_file($write_arch_src),
    qr/^\tprovides[ ]=[ ]openi2pd=1[.]2[.]4$/xm,
    'Arch .SRCINFO versioned provides updated'
);
like( read_file($write_arch_git_pkg),
    qr/^pkgver=1[.]2[.]4$/xm, 'Arch git PKGBUILD pkgver updated' );
like(
    read_file($write_arch_git_pkg),
qr{source=\("git\+https://github\.com/daviduhden/openi2pd\.git#branch=main"\)}x,
    'Arch git PKGBUILD keeps declared VCS source'
);
like( read_file($write_arch_git_pkg),
    qr/^sha256sums=\('SKIP'\)$/xm, 'Arch git PKGBUILD keeps SKIP checksum' );
like(
    read_file($write_arch_git_src),
    qr/^\tsource[ ]=[ ]git\+https:/xm,
    'Arch git .SRCINFO keeps VCS source'
);
like(
    read_file($write_arch_git_src),
    qr/^\tsha256sums[ ]=[ ]SKIP$/xm,
    'Arch git .SRCINFO keeps SKIP'
);
like(
    read_file($write_arch_git_src),
    qr/^\tdepends[ ]=[ ]openi2pd-git=1[.]2[.]4-1$/xm,
    'Arch git .SRCINFO versioned dependency updated'
);
like(
    read_file($write_arch_git_src),
    qr/^\tprovides[ ]=[ ]openi2pd-git=1[.]2[.]4$/xm,
    'Arch git .SRCINFO versioned provides updated'
);
like( read_file($write_artix_base_pkg),
    qr/^pkgver=1[.]2[.]4$/xm, 'Artix base PKGBUILD pkgver updated' );
like(
    read_file($write_artix_base_src),
    qr/^\tsha256sums[ ]=[ ]\Q$NEW_SHA\E$/xm,
    'Artix base .SRCINFO checksum updated'
);
like( read_file($write_artix_init_pkg),
    qr/^pkgver=1[.]2[.]4$/xm, 'Artix init PKGBUILD pkgver updated' );
like(
    read_file($write_artix_init_src),
    qr/^\tpkgver[ ]=[ ]1[.]2[.]4$/xm,
    'Artix init .SRCINFO pkgver updated'
);
like(
    read_file($write_artix_init_src),
    qr/^\tsource[ ]=[ ]i2pd[.]openrc$/xm,
    'Artix init .SRCINFO local source preserved'
);

is( read_file($static_path), $static_before, 'static spec unchanged' );
is( read_file("$write_tree/debian/changelog"),
    $debian_before, 'Debian changelog unchanged by write' );
is( read_file("$write_tree/android/app/build.gradle"),
    $android_before, 'Android build version unchanged by write' );
is( read_file($unrelated_doc),
    $doc_before, 'historical release readiness untouched' );
is( read_file($unrelated_changelog), $changelog_before, 'CHANGELOG untouched' );
is( read_file($alias_man),           $alias_before,     'man alias untouched' );
is( read_file("$write_tree/contrib/static/unrelated.txt"),
    "unrelated-static-marker\n", 'unrelated file untouched' );

SKIP: {
    skip 'mode preservation requires POSIX', 1
      if $^O eq 'MSWin32' || $^O eq 'msys' || $^O eq 'cygwin';
    my @info = stat $write_formula;
    is( $info[2] & oct('0777'),
        oct('0640'), 'write preserves existing file permissions' );
}

my @updated_files = (
    $write_header,
    $write_rpm,
    $write_git_rpm,
    $write_source_sha,
    $write_formula,
    $write_tap,
    $write_openbsd,
    $write_arch_pkg,
    $write_arch_src,
    $write_arch_git_pkg,
    $write_arch_git_src,
    $write_artix_base_pkg,
    $write_artix_base_src,
    $write_artix_init_pkg,
    $write_artix_init_src,
    ( map { "$write_tree/man/$_.1" }
          qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools) ),
    $write_ctl,
);
my %after_first     = map { $_ => read_file($_) } @updated_files;
my $rpm_entry_count = () =
  $new_rpm =~ /\*[ ]Fri[ ]Jan[ ]10[ ]2025[ ].*[ ]-[ ]1[.]2[.]4-1$/xmg;
is( $rpm_entry_count, 1, 'new RPM changelog entry appears once' );

( $code, $out, $err ) = invoke(
    '--write',    '--tree',          $write_tree, '--version',
    $NEW_VERSION, '--source-sha256', $NEW_SHA,    '--changelog-date',
    $DATE,        '--tap-formula',   $write_tap
);
is( $code, 0,  'second write is idempotent' );
is( $err,  '', 'second write emits no stderr' );
for my $path (@updated_files) {
    is( read_file($path), $after_first{$path},
        "second write leaves $path unchanged" );
}
my $new_rpm_again = read_file($write_rpm);
my $again_count   = () =
  $new_rpm_again =~ /\*[ ]Fri[ ]Jan[ ]10[ ]2025[ ].*[ ]-[ ]1[.]2[.]4-1$/xmg;
is( $again_count, 1, 'second write does not duplicate changelog entry' );

# Optional formula version line absent: check passes, write omits it.
my $no_version = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $no_version_formula =
  "$no_version->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $no_version_text = read_file($no_version_formula);
$no_version_text =~ s/^[ ][ ]version[ ]"[^"]+"\n//xm;
write_file( $no_version_formula, $no_version_text );
my $no_version_tap = read_file( $no_version->{tap} );
$no_version_tap =~ s/^[ ][ ]version[ ]"[^"]+"\n//xm;
write_file( $no_version->{tap}, $no_version_tap );
( $code, $out, $err ) = invoke( '--check', '--tree', $no_version->{tree},
    '--tap-formula', $no_version->{tap} );
is( $code, 0, 'formula without explicit version passes check' );
( $code, $out, $err ) = invoke(
    '--write',           '--tree',
    $no_version->{tree}, '--version',
    $NEW_VERSION,        '--source-sha256',
    $NEW_SHA,            '--changelog-date',
    $DATE,               '--tap-formula',
    $no_version->{tap}
);
is( $code, 0, 'formula without version line writes cleanly' );
my $written_no_version = read_file($no_version_formula);
like(
    $written_no_version,
    qr/v1[.]2[.]4\/openi2pd-1[.]2[.]4-source/x,
    'formula without version line updates URL'
);
unlike(
    $written_no_version,
    qr/^[ ][ ]version[ ]"/xm,
    'write does not add a version line'
);

# Invalid operands reject without modifying the fixture.
my $reject         = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $reject_header  = "$reject->{tree}/libi2pd/version.h";
my $reject_formula = "$reject->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $reject_header_before  = read_file($reject_header);
my $reject_formula_before = read_file($reject_formula);
( $code, $out, $err ) = invoke( '--write', '--tree', $reject->{tree},
    '--version', $NEW_VERSION, '--source-sha256', 'abc' );
is( $code, 2, 'invalid checksum is rejected with usage status' );
( $code, $out, $err ) = invoke( '--write', '--tree', $reject->{tree},
    '--version', '1.2', '--source-sha256', $NEW_SHA );
is( $code, 2, 'invalid version is rejected with usage status' );
( $code, $out, $err ) = invoke(
    '--write',    '--tree',          $reject->{tree}, '--version',
    $NEW_VERSION, '--source-sha256', $NEW_SHA,        '--changelog-date',
    'tomorrow'
);
is( $code, 2, 'invalid changelog date is rejected' );
( $code, $out, $err ) = invoke(
    '--write',       '--tree',
    $reject->{tree}, '--version',
    $NEW_VERSION,    '--source-sha256',
    $NEW_SHA,        '--changelog-date',
    'Thu Jan 10 2025'
);
is( $code, 2, 'wrong weekday in changelog date is rejected' );
like( $err, qr/--changelog-date/x,
    'weekday diagnostic names changelog date option' );
( $code, $out, $err ) = invoke(
    '--write',       '--tree',
    $reject->{tree}, '--version',
    $NEW_VERSION,    '--source-sha256',
    $NEW_SHA,        '--changelog-date',
    'Fri Feb 30 2025'
);
is( $code, 2, 'invalid calendar day in changelog date is rejected' );
{
    local $ENV{SOURCE_DATE_EPOCH} = 'not-a-number';
    ( $code, $out, $err ) = invoke( '--write', '--tree', $reject->{tree},
        '--version', $NEW_VERSION, '--source-sha256', $NEW_SHA );
    is( $code, 2, 'invalid SOURCE_DATE_EPOCH is rejected' );
    like( $err, qr/SOURCE_DATE_EPOCH/,
        'invalid SOURCE_DATE_EPOCH diagnostic names the variable' );
}
is( read_file($reject_header),
    $reject_header_before, 'rejected writes leave version header unchanged' );
is( read_file($reject_formula),
    $reject_formula_before, 'rejected writes leave formula unchanged' );

# Structural validation must fail before any file is written.
my $validate         = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $validate_formula = "$validate->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $validate_header  = "$validate->{tree}/libi2pd/version.h";
my $validate_header_before = read_file($validate_header);
my $broken_formula         = read_file($validate_formula);
$broken_formula =~ s/^[ ][ ]sha256[ ]"[0-9a-f]+"\n//xm;
write_file( $validate_formula, $broken_formula );
( $code, $out, $err ) = invoke(
    '--write',         '--tree',
    $validate->{tree}, '--version',
    $NEW_VERSION,      '--source-sha256',
    $NEW_SHA,          '--changelog-date',
    $DATE
);
is( $code, 1, 'write rejects structurally invalid formula' );
like( $err, qr/sha256/, 'structural diagnostic names missing formula field' );
is( read_file($validate_header),
    $validate_header_before, 'failed validation does not write earlier files' );
is( read_file($validate_formula),
    $broken_formula, 'failed validation leaves invalid formula unchanged' );

# Deterministic date policy: SOURCE_DATE_EPOCH overrides local time.
{
    local $ENV{SOURCE_DATE_EPOCH} = '1736467200';
    my $epoch_fixture = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
    ( $code, $out, $err ) = invoke( '--write', '--tree', $epoch_fixture->{tree},
        '--version', $NEW_VERSION, '--source-sha256', $NEW_SHA );
    is( $code, 0,  'write with SOURCE_DATE_EPOCH succeeds' );
    is( $err,  '', 'SOURCE_DATE_EPOCH write emits no stderr' );
    like( read_file("$epoch_fixture->{tree}/contrib/rpm/i2pd.spec"),
        qr/^\Q$release_entry\E$/mx,
        'SOURCE_DATE_EPOCH selects the UTC changelog date' );
}
{
    local $ENV{SOURCE_DATE_EPOCH} = undef;
    delete $ENV{SOURCE_DATE_EPOCH};
    my $source_date_fixture = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
    ( $code, $out, $err ) =
      invoke( '--write', '--tree', $source_date_fixture->{tree},
        '--version', $NEW_VERSION, '--source-sha256', $NEW_SHA );
    is( $code, 0, 'write without explicit date succeeds deterministically' );
    my $default_entry = "* Wed Jan 08 2025 $release_author - $NEW_VERSION-1";
    like(
        read_file("$source_date_fixture->{tree}/contrib/rpm/i2pd.spec"),
        qr/^\Q$default_entry\E$/mx,
        'default date derives from the top Debian changelog UTC date'
    );
}

# Arch and Artix PKGBUILD/.SRCINFO checks.
my $arch_pkgver      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_pkgver_pkg  = "$arch_pkgver->{tree}/contrib/arch/openi2pd/PKGBUILD";
my $arch_pkgver_text = read_file($arch_pkgver_pkg);
$arch_pkgver_text =~ s/^pkgver=1[.]2[.]3$/pkgver=9.9.9/xm;
write_file( $arch_pkgver_pkg, $arch_pkgver_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_pkgver->{tree} );
is( $code, 1, 'Arch PKGBUILD pkgver mismatch exits 1' );
like(
    $err,
    qr/contrib\/arch\/openi2pd\/PKGBUILD.*pkgver/x,
    'Arch pkgver mismatch names the PKGBUILD'
);
like( $err, qr/expected[ ]1[.]2[.]3/x, 'Arch pkgver diagnostic names target' );

my $arch_pkgrel      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_pkgrel_pkg  = "$arch_pkgrel->{tree}/contrib/arch/openi2pd/PKGBUILD";
my $arch_pkgrel_text = read_file($arch_pkgrel_pkg);
$arch_pkgrel_text =~ s/^pkgrel=1$/pkgrel=0/xm;
write_file( $arch_pkgrel_pkg, $arch_pkgrel_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_pkgrel->{tree} );
is( $code, 1, 'Arch PKGBUILD pkgrel format error exits 1' );
like(
    $err,
    qr/contrib\/arch\/openi2pd\/PKGBUILD.*pkgrel/x,
    'Arch pkgrel diagnostic names the PKGBUILD'
);

my $arch_skip      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_skip_pkg  = "$arch_skip->{tree}/contrib/arch/openi2pd/PKGBUILD";
my $arch_skip_text = read_file($arch_skip_pkg);
$arch_skip_text =~ s/^sha256sums=\('\Q$SAMPLE_SHA\E'\)$/sha256sums=('SKIP')/xm;
write_file( $arch_skip_pkg, $arch_skip_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_skip->{tree} );
is( $code, 1, 'stable Arch PKGBUILD rejects SKIP checksum' );
like(
    $err,
    qr/stable release sha256sums must not be SKIP/,
    'stable SKIP diagnostic explains the forbidden checksum'
);

my $arch_digest      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_digest_pkg  = "$arch_digest->{tree}/contrib/arch/openi2pd/PKGBUILD";
my $arch_digest_text = read_file($arch_digest_pkg);
$arch_digest_text =~ s/\Q$SAMPLE_SHA\E/$NEW_SHA/x;
write_file( $arch_digest_pkg, $arch_digest_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_digest->{tree} );
is( $code, 1, 'stable Arch PKGBUILD checksum mismatch exits 1' );
like(
    $err,
    qr/contrib\/arch\/openi2pd\/PKGBUILD.*stable[ ]release[ ]sha256/x,
    'stable digest diagnostic names the PKGBUILD and field'
);

for my $case (
    [
        'pkgver',
        sub {
            my ($text) = @_;
            $text =~ s/^\tpkgver[ ]=[ ]1[.]2[.]3$/\tpkgver = 9.9.9/xm;
            return ( $text, qr/\.SRCINFO.*pkgver[ ]is[ ]9[.]9[.]9/x );
        },
    ],
    [
        'pkgrel',
        sub {
            my ($text) = @_;
            $text =~ s/^\tpkgrel[ ]=[ ]1$/\tpkgrel = 2/xm;
            return ( $text, qr/\.SRCINFO.*pkgrel[ ]is[ ]2/x );
        },
    ],
    [
        'source',
        sub {
            my ($text) = @_;
            $text =~
s{v1[.]2[.]3/openi2pd-1[.]2[.]3-source}{v9.9.9/openi2pd-9.9.9-source}x;
            return ( $text, qr/\.SRCINFO.*source[ ]is/x );
        },
    ],
    [
        'sha256sums',
        sub {
            my ($text) = @_;
            $text =~ s/\Q$SAMPLE_SHA\E/$NEW_SHA/x;
            return ( $text, qr/\.SRCINFO.*sha256sums[ ]is/x );
        },
    ],
    [
        'depends',
        sub {
            my ($text) = @_;
            $text =~
s/^\tdepends[ ]=[ ]openi2pd=1[.]2[.]3-1$/\tdepends = openi2pd=9.9.9-1/xm;
            my $detail =
              'depends is openi2pd=9.9.9-1, expected openi2pd=1.2.3-1';
            return ( $text, qr/\.SRCINFO.*\Q$detail\E/x );
        },
    ],
    [
        'provides',
        sub {
            my ($text) = @_;
            $text =~
s/^\tprovides[ ]=[ ]openi2pd=1[.]2[.]3$/\tprovides = openi2pd=9.9.9/xm;
            my $detail = 'provides is openi2pd=9.9.9, expected openi2pd=1.2.3';
            return ( $text, qr/\.SRCINFO.*\Q$detail\E/x );
        },
    ],
  )
{
    my ( $field, $mutate ) = @{$case};
    my $fixture      = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
    my $srcinfo_path = "$fixture->{tree}/contrib/arch/openi2pd/.SRCINFO";
    my ( $changed, $pattern ) = $mutate->( read_file($srcinfo_path) );
    write_file( $srcinfo_path, $changed );
    ( $code, $out, $err ) = invoke( '--check', '--tree', $fixture->{tree} );
    is( $code, 1, "stale Arch .SRCINFO $field exits 1" );
    like( $err, $pattern, "stale Arch .SRCINFO $field diagnostic" );
}

my $stale_git_depends = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $stale_git_src =
  "$stale_git_depends->{tree}/contrib/arch/openi2pd-git/.SRCINFO";
my $stale_git_text = read_file($stale_git_src);
$stale_git_text =~
s/^\tdepends[ ]=[ ]openi2pd-git=1[.]2[.]3-1$/\tdepends = openi2pd-git=9.9.9-1/xm;
write_file( $stale_git_src, $stale_git_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $stale_git_depends->{tree} );
is( $code, 1, 'stale Arch git .SRCINFO versioned dependency exits 1' );
like(
    $err,
    qr/\.SRCINFO.*depends[ ]is[ ]openi2pd-git=9[.]9[.]9-1/x,
    'stale Arch git .SRCINFO versioned dependency diagnostic'
);

my $arch_git_bad = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_git_bad_pkg =
  "$arch_git_bad->{tree}/contrib/arch/openi2pd-git/PKGBUILD";
my $arch_git_bad_text = read_file($arch_git_bad_pkg);
$arch_git_bad_text =~ s/sha256sums=\('SKIP'\)/sha256sums=\('$NEW_SHA'\)/x;
write_file( $arch_git_bad_pkg, $arch_git_bad_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_git_bad->{tree} );
is( $code, 1, 'git PKGBUILD rejects an invented checksum' );
like(
    $err,
    qr/VCS[ ]source[ ]sha256sums.*SKIP|expected[ ]SKIP/x,
    'git invented checksum diagnostic names SKIP'
);

my $arch_git_source = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_git_source_pkg =
  "$arch_git_source->{tree}/contrib/arch/openi2pd-git/PKGBUILD";
my $arch_git_source_text = read_file($arch_git_source_pkg);
$arch_git_source_text =~
  s{git\+https://github[.]com/daviduhden/openi2pd[.]git#branch=main}
   {https://github.com/daviduhden/openi2pd/releases/download/v$SAMPLE_VERSION/openi2pd-$SAMPLE_VERSION-source.tar.gz}x;
write_file( $arch_git_source_pkg, $arch_git_source_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_git_source->{tree} );
is( $code, 1, 'git PKGBUILD rejects a release archive instead of VCS source' );
like(
    $err,
    qr/git[ ]recipe[ ]must[ ]declare[ ]a[ ]git\+[ ]VCS[ ]source/x,
    'git release-source diagnostic requires declared VCS source'
);

my $arch_duplicate = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $arch_duplicate_pkg =
  "$arch_duplicate->{tree}/contrib/arch/openi2pd/PKGBUILD";
my $arch_duplicate_text = read_file($arch_duplicate_pkg);
$arch_duplicate_text .= "pkgver=$SAMPLE_VERSION\n";
write_file( $arch_duplicate_pkg, $arch_duplicate_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $arch_duplicate->{tree} );
is( $code, 1, 'duplicate PKGBUILD pkgver exits 1' );
like(
    $err,
    qr/duplicate pkgver/,
    'duplicate pkgver diagnostic names the field'
);

my $artix_stale = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $artix_stale_src =
  "$artix_stale->{tree}/contrib/artix/openi2pd-openrc/.SRCINFO";
my $artix_stale_text = read_file($artix_stale_src);
$artix_stale_text =~ s/^\tpkgver[ ]=[ ]1[.]2[.]3$/\tpkgver = 9.9.9/xm;
write_file( $artix_stale_src, $artix_stale_text );
( $code, $out, $err ) =
  invoke( '--check', '--tree', $artix_stale->{tree} );
is( $code, 1, 'stale Artix init .SRCINFO exits 1' );
like(
    $err,
    qr/contrib\/artix\/openi2pd-openrc\/[.]SRCINFO.*pkgver/x,
    'Artix init .SRCINFO diagnostic names the path and field'
);

my $missing_srcinfo        = make_fixture( $SAMPLE_VERSION, $SAMPLE_SHA );
my $missing_srcinfo_header = "$missing_srcinfo->{tree}/libi2pd/version.h";
my $missing_srcinfo_before = read_file($missing_srcinfo_header);
unlink "$missing_srcinfo->{tree}/contrib/arch/openi2pd/.SRCINFO"
  or die "remove .SRCINFO fixture: $!\n";
( $code, $out, $err ) = invoke(
    '--write',                '--tree',
    $missing_srcinfo->{tree}, '--version',
    $NEW_VERSION,             '--source-sha256',
    $NEW_SHA,                 '--changelog-date',
    $DATE
);
is( $code, 1, 'write rejects a missing paired .SRCINFO' );
like(
    $err,
    qr/missing[ ]paired.*\.SRCINFO/x,
    'missing .SRCINFO diagnostic names the expected sidecar'
);
is( read_file($missing_srcinfo_header),
    $missing_srcinfo_before,
    'missing .SRCINFO validation failure does not write the header' );

done_testing();

=head1 NAME

update-packaging-metadata.t - static fixture regressions for packaging metadata

=head1 SYNOPSIS

    prove -v tools/tests/update-packaging-metadata.t

=head1 DESCRIPTION

Creates temporary repository fixtures and invokes
F<tools/scripts/update-packaging-metadata.pl> with the current Perl
interpreter. Covers help/usage exits, matching checks, version/checksum/formula
mismatches, strict F<version.h> parsing, published predecessor transitions
through 4.3.1/4.3.0 and refusal to relabel old digests, read-only check
behavior, complete write updates, tap formula synchronization, changelog
preservation and idempotence, optional formula version lines, permissions,
invalid operands and pre-write validation.

=head1 OUTPUT AND EXIT STATUS

TAP output on STDOUT. Exits non-zero when an assertion fails. No network,
package manager, compiler, build or real repository mutation is performed.

=head1 DEPENDENCIES

Core Perl 5.16 with Test::More, File::Temp, File::Path, File::Spec,
File::Basename, FindBin, IPC::Open3 and Errno.

=head1 PORTABILITY

Fixtures are private temporary directories. Mode preservation is skipped on
Windows where POSIX permission bits are not meaningful.

=cut
