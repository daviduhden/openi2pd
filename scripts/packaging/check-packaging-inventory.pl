#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# OpenI2Pd: check packaging inventory.
#
# Compile-free, read-only structural validation of the maintained
# Debian, Devuan, Ubuntu, RPM, Homebrew, OpenBSD, AppArmor, Arch,
# Artix, Gentoo, Nix/NixOS and GNU Guix packaging templates plus the
# Windows, BSD and macOS distribution documentation. The checker never
# builds, installs, writes, downloads or invokes a package manager;
# missing files are reported as diagnostics and return exit status 1
# rather than aborting.
#

use 5.016;
use strict;
use warnings;

use Cwd            qw(abs_path);
use File::Basename qw(basename dirname);
use File::Spec;
use FindBin      qw($Bin);
use Getopt::Long qw(GetOptionsFromArray);

my $VERSION_PATTERN =
  qr/\A(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\z/x;
my $SHA256_PATTERN         = qr/\A[0-9a-fA-F]{64}\z/x;
my $PKGREL_PATTERN         = qr/\A[1-9][0-9]*(?:\.[1-9][0-9]*)?\z/x;
my $numeric_version        = qr/[0-9]+\.[0-9]+\.[0-9]+/x;
my $project_url            = 'https://github.com/daviduhden/openi2pd';
my $DESKTOP_ENTRY          = 'contrib/openi2pd.desktop';
my $APPSTREAM_METADATA     = 'contrib/openi2pd.metainfo.xml';
my $init_name              = qr/init|openrc|runit|s6|dinit|service/x;
my $init_identity          = qr/(?<![A-Za-z])$init_name(?![A-Za-z])/x;
my $PRODUCT_VERSION_HEADER = 'libi2pd/version.h';
my $RPM_STABLE             = 'contrib/rpm/i2pd.spec';
my $RPM_GIT                = 'contrib/rpm/i2pd-git.spec';
my $RPM_STATIC             = 'contrib/static/i2pd.spec';
my $RPM_SOURCE_SHA         = 'contrib/rpm/source.sha256';
my $FORMULA                = 'contrib/homebrew/Formula/openi2pd.rb';
my $OPENBSD_MAKEFILE       = 'contrib/openbsd/port/Makefile';
my $OPENBSD_PLIST          = 'contrib/openbsd/port/PLIST';
my $OPENBSD_INSTALLER      = 'contrib/openbsd/port/install-examples.sh';
my $GENTOO_ROOT            = 'contrib/gentoo';
my $GENTOO_EBUILD_DIR      = 'contrib/gentoo/net-vpn/openi2pd';
my $GENTOO_METADATA        = 'contrib/gentoo/net-vpn/openi2pd/metadata.xml';
my $GENTOO_GROUP           = 'contrib/gentoo/acct-group/i2pd/i2pd-0.ebuild';
my $GENTOO_USER            = 'contrib/gentoo/acct-user/i2pd/i2pd-0.ebuild';
my $NIX_PACKAGE            = 'contrib/nix/openi2pd.nix';
my $NIX_MODULE             = 'contrib/nix/nixos-module.nix';
my $GUIX_PACKAGE           = 'contrib/guix/openi2pd.scm';
my $GUIX_SERVICE           = 'contrib/guix/openi2pd-service.scm';
my @NEW_PACKAGING_DOCS     = qw(
  GENTOO.md NIX.md GUIX.md WINDOWS.md FREEBSD.md NETBSD.md MACOS.md
);
my $I2PDCTL              = 'tools/scripts/i2pdctl';
my $DEBIAN_CHANGELOG     = 'debian/changelog';
my $DEBIAN_CONTROL       = 'debian/control';
my $DEBIAN_RULES         = 'debian/rules';
my $DEBIAN_DRIVER        = 'debian/build-driver.sh';
my $ANDROID_BUILD_GRADLE = 'android/app/build.gradle';
my @MAN_PAGES            =
  qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools);
my %DEBIAN_CLIENT_PROFILES = (
    'i2pd-mail'         => '<pkg.i2pd.mail !pkg.i2pd.openpgp>',
    'i2pd-mail-openpgp' => '<pkg.i2pd.mail pkg.i2pd.openpgp>',
    'i2pd-irc'          => '<pkg.i2pd.irc !pkg.i2pd.otr>',
    'i2pd-irc-otr'      => '<pkg.i2pd.irc pkg.i2pd.otr>',
);
my @NATIVE_TOOLS         = qw(
  autoconf_i2pd b33address b33offlinekeys famtool i2pbase64 keygen keyinfo
  offlinekeys regaddr regaddr_3ld regaddralias routerinfo vain verifyhost
  x25519
);
my @REQUIRED_PACKAGING_DOCS = qw(
  README.md DEBIAN.md DEVUAN.md UBUNTU.md APPARMOR.md ARCH.md ARTIX.md
  PACMAN.md FEDORA.md FEDORA-ATOMIC.md SELINUX.md HOMEBREW.md
  REPRODUCIBILITY.md COMPATIBILITY.md INIT-SYSTEMS.md
  GENTOO.md NIX.md GUIX.md WINDOWS.md FREEBSD.md NETBSD.md MACOS.md
);
my @REQUIRED_PACKAGING_FILES = qw(
  LICENSE NOTICE tools/LICENSE docs/LICENSE
  debian/control debian/changelog debian/rules debian/build-driver.sh
  debian/i2pd.install debian/i2pd-tui.install debian/copyright
  debian/i2pd-mail.install debian/i2pd-mail-openpgp.install
  debian/i2pd-irc.install debian/i2pd-irc-otr.install
  debian/tests/control debian/tests/smoke debian/i2pd.sysusers
  contrib/rpm/i2pd.spec contrib/rpm/i2pd-git.spec contrib/rpm/source.sha256
  contrib/static/i2pd.spec contrib/homebrew/Formula/openi2pd.rb
  contrib/openi2pd.desktop contrib/openi2pd.metainfo.xml
  contrib/openbsd/port/Makefile contrib/openbsd/port/PLIST
  contrib/openbsd/port/install-examples.sh
  contrib/apparmor/usr.bin.i2pd
  contrib/apparmor/usr.bin.i2pd-tui
  contrib/apparmor/docker-i2pd docs/mkdocs.yml
  contrib/gentoo/metadata/layout.conf
  contrib/gentoo/profiles/repo_name
  contrib/gentoo/net-vpn/openi2pd/metadata.xml
  contrib/gentoo/acct-group/i2pd/i2pd-0.ebuild
  contrib/gentoo/acct-user/i2pd/i2pd-0.ebuild
  contrib/gentoo/README.md
  contrib/nix/openi2pd.nix contrib/nix/nixos-module.nix
  contrib/nix/README.md
  contrib/guix/openi2pd.scm contrib/guix/openi2pd-service.scm
  contrib/guix/README.md
);
my @WEEKDAY_NAMES = qw(Sun Mon Tue Wed Thu Fri Sat);
my @MONTH_NAMES   = qw(Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec);

my $root;
my @diagnostics;
my %seen_file_error;

sub usage_text {
    return <<'USAGE';
usage: check-packaging-inventory.pl [--root ROOT] [--help]

Read-only, compile-free validation of the maintained OpenI2Pd packaging
inventory. Missing files, malformed fields, mismatched versions, stale
.SRCINFO metadata, unsafe AppArmor rules and broken packaging documentation
links are reported with exit status 1. The checker writes nothing.

options:
  --root ROOT   Repository root (default: this checkout)
  --help        Show this help on stdout and exit 0

Exit status: 0 consistent; 1 packaging defect or missing input; 2 invalid usage.
USAGE
}

sub usage_error {
    my ($message) = @_;
    print STDERR "check-packaging-inventory: $message\n";
    exit 2;
}

sub add_error {
    my ( $relative, $message ) = @_;
    push @diagnostics, "$relative: $message";
    return;
}

sub require_token {
    my ( $relative, $text, $token, $description ) = @_;
    return if !defined $text;
    add_error( $relative, "missing $description: $token" )
      if index( $text, $token ) < 0;
    return;
}

sub tree_path {
    my ($relative) = @_;
    return File::Spec->catfile( $root, split m{/}x, $relative );
}

sub read_required {
    my ($relative) = @_;
    my $path = tree_path($relative);
    if ( !-e $path ) {
        add_error( $relative, 'missing file' )
          unless $seen_file_error{$relative}++;
        return;
    }
    if ( !-f $path ) {
        add_error( $relative, 'not a regular file' )
          unless $seen_file_error{$relative}++;
        return;
    }
    open my $handle, '<:raw', $path
      or do {
        add_error( $relative, "cannot read: $!" )
          unless $seen_file_error{$relative}++;
        return;
      };
    local $/ = undef;
    my $text = <$handle>;
    close $handle
      or do {
        add_error( $relative, "cannot close: $!" );
        return;
      };
    return defined $text ? $text : '';
}

sub path_exists {
    my ($relative) = @_;
    return -e tree_path($relative) ? 1 : 0;
}

sub entry_exists {
    my ( $relative, $kind ) = @_;
    my $path = tree_path($relative);
    my $ok   = $kind eq 'dir' ? -d $path : -f $path;
    add_error( $relative, "missing $kind" ) unless $ok;
    return $ok;
}

sub strip_hash_comment {
    my ($line) = @_;
    my $quote  = '';
    my $length = length $line;
    for ( my $index = 0 ; $index < $length ; ++$index ) {
        my $char = substr( $line, $index, 1 );
        if ( length $quote ) {
            if ( $quote eq '"' && $char eq '\\' ) {
                ++$index;
                next;
            }
            if ( $char eq $quote ) {
                $quote = '';
            }
            next;
        }
        if ( $char eq '\\' ) {
            ++$index;
            next;
        }
        if ( $char eq "'" || $char eq '"' ) {
            $quote = $char;
            next;
        }
        if ( $char eq '#'
            && ( $index == 0 || substr( $line, $index - 1, 1 ) =~ /\s/x ) )
        {
            return substr( $line, 0, $index );
        }
    }
    return $line;
}

sub strip_comment_lines {
    my ($text) = @_;
    return join "\n", grep { /\S/x && !/\A\s*\#/x }
      map { strip_hash_comment($_) }
      split /\n/x, $text, -1;
}

sub leap_year {
    my ($year) = @_;
    return ( ( $year % 4 == 0 && $year % 100 != 0 ) || $year % 400 == 0 )
      ? 1
      : 0;
}

sub days_in_month {
    my ( $year, $month ) = @_;
    my @days = ( 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 );
    return 29 if $month == 2 && leap_year($year);
    return $days[$month] // 0;
}

sub days_from_civil {
    my ( $year, $month, $day ) = @_;
    $year -= 1 if $month <= 2;
    my $era = int( $year / 400 );
    $era -= 1 if $year < 0 && $year % 400 != 0;
    my $yoe = $year - $era * 400;
    my $mp  = ( $month + 9 ) % 12;
    my $doy = int( ( 153 * $mp + 2 ) / 5 ) + $day - 1;
    my $doe = $yoe * 365 + int( $yoe / 4 ) - int( $yoe / 100 ) + $doy;
    return $era * 146097 + $doe - 719468;
}

sub weekday_index {
    my ( $year, $month, $day ) = @_;
    my $days  = days_from_civil( $year, $month, $day );
    my $index = ( $days + 4 ) % 7;
    $index += 7 if $index < 0;
    return $index;
}

sub month_index {
    my ($name) = @_;
    for my $index ( 0 .. $#MONTH_NAMES ) {
        return $index if $MONTH_NAMES[$index] eq $name;
    }
    return -1;
}

sub validate_calendar_parts {
    my ( $weekday, $month, $day, $year ) = @_;
    my $mi = month_index($month);
    return ( 0, 'unrecognized month name' ) if $mi < 0;
    return ( 0, 'year is out of range' )    if $year < 1 || $year > 9999;
    my $limit = days_in_month( $year, $mi + 1 );
    return ( 0, 'day is out of range for the month' )
      if $day < 1 || $day > $limit;
    my $expected = $WEEKDAY_NAMES[ weekday_index( $year, $mi + 1, $day ) ];
    return ( 0, "weekday $weekday does not match $expected" )
      if $weekday ne $expected;
    return ( 1, undef );
}

sub parse_version_header {
    my ( $relative, $text ) = @_;
    my @lines = split /\n/x, $text, -1;
    s/\r\z//x for @lines;
    my %value;
    for my $field (qw(MAJOR MINOR MICRO)) {
        my @rows =
          grep { /\A\#define\s+I2PD_VERSION_\Q$field\E\s+/x } @lines;
        if ( @rows != 1 ) {
            add_error( $relative,
                "missing or duplicate product $field declaration" );
            return;
        }
        my ($number) = $rows[0] =~
          /\A\#define\s+I2PD_VERSION_\Q$field\E\s+(0|[1-9][0-9]*)\z/x;
        if ( !defined $number ) {
            add_error( $relative, "invalid product $field declaration" );
            return;
        }
        $value{$field} = $number;
    }
    return "$value{MAJOR}.$value{MINOR}.$value{MICRO}";
}

sub check_no_python_or_inline {
    my ( $relative, $text, $kind ) = @_;
    $kind //= 'source';
    return unless defined $text;
    my @lines = split /\n/x, $text, -1;
    for my $line_index ( 0 .. $#lines ) {
        my $line = $lines[$line_index];
        my $code = $line;
        if (   $kind eq 'shell'
            || $kind eq 'recipe'
            || $kind eq 'ruby'
            || $kind eq 'makefile' )
        {
            $code = strip_hash_comment($line);
        }
        next unless $code =~ /\S/x;
        $code =~ s/\bpolicycoreutils-python-utils\b//gx;
        if (   $code =~ /\b(?:python|pypy)[0-9.]*\b/x
            || $code =~ /\bpip[0-9.]*\b/x
            || $code =~ /\bpy\s+-3\b/x )
        {
            add_error( $relative,
                    'line '
                  . ( $line_index + 1 )
                  . ': Python invocation is forbidden in maintained packaging'
            );
        }
        if (   $code =~ /\bperl\b[^\n;|&]*?(?:\s|^)-[A-Za-z]*[eE][A-Za-z]*\b/x
            || $code =~ /\b(?:python|pypy)[0-9.]*\s+-c\b/x
            || $code =~ /\b(?:ruby|node)\b[^\n;|&]*?\s-(?:e|E)\b/x
            || $code =~ /<<-?\s*['"]?(?:PERL|PYTHON|RUBY|NODE)\b/x )
        {
            add_error( $relative,
                    'line '
                  . ( $line_index + 1 )
                  . ': inline interpreter source is forbidden' );
        }
    }
    return;
}

sub list_files_recursive {
    my ( $relative_dir, $pattern, $output ) = @_;
    my $directory = tree_path($relative_dir);
    return if !-d $directory || -l $directory;
    opendir my $handle, $directory or return;
    my @entries = sort grep { $_ ne '.' && $_ ne '..' } readdir $handle;
    closedir $handle;
    for my $entry (@entries) {
        my $path     = File::Spec->catfile( $directory, $entry );
        my $relative = "$relative_dir/$entry";
        next if -l $path;
        if ( -d $path ) {
            list_files_recursive( $relative, $pattern, $output );
        }
        elsif ( -f $path && ( !$pattern || $entry =~ $pattern ) ) {
            push @{$output}, $relative;
        }
    }
    return;
}

sub check_python_files_in_tree {
    my ($relative_dir) = @_;
    my @files;
    list_files_recursive( $relative_dir, qr/\.(?:py|pyw|pyi|pyx|pxd)\z/ix,
        \@files );
    add_error( $_, 'maintained Python source is forbidden' ) for @files;
    my @all;
    list_files_recursive( $relative_dir, undef, \@all );
    for my $relative (@all) {
        my $path = tree_path($relative);
        open my $handle, '<:raw', $path or next;
        read( $handle, my $prefix, 512 );
        close $handle;
        next unless defined $prefix;
        if ( $prefix =~ /^\s*\#!.*\b(?:python|pypy)[0-9.]*\b/imx ) {
            add_error( $relative, 'Python shebang is forbidden' );
        }
    }
    return;
}

sub parse_debian_control {
    my ( $relative, $text ) = @_;
    my @stanzas;
    my $current;
    my $field;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        if ( $line =~ /\A\s*\#/x ) {
            next;
        }
        if ( $line =~ /\A\s*\z/x ) {
            push @stanzas, $current if defined $current;
            $current = undef;
            $field   = undef;
            next;
        }
        if ( $line =~ /\A([A-Za-z0-9][A-Za-z0-9-]*):\s*(.*)\z/x ) {
            my ( $name, $value ) = ( $1, $2 );
            $current //= { fields => {}, order => [], line => $line_no };
            if ( exists $current->{fields}{$name} ) {
                add_error( $relative,
                    "line $line_no: duplicate field $name in stanza" );
            }
            else {
                push @{ $current->{order} }, $name;
            }
            $current->{fields}{$name} = $value;
            $current->{lines}{$name}  = $line_no;
            $field                    = $name;
            next;
        }
        if ( $line =~ /\A[ \t]+(\S.*)\z/x && defined $field ) {
            my $value = $1;
            $current->{fields}{$field} .= ' ' . $value;
            next;
        }
        add_error( $relative, "line $line_no: malformed control line" );
    }
    push @stanzas, $current if defined $current;
    return \@stanzas;
}

sub stanza_by_field {
    my ( $stanzas, $field, $value ) = @_;
    for my $stanza ( @{$stanzas} ) {
        if ( defined $value ) {
            return $stanza
              if defined $stanza->{fields}{$field}
              && $stanza->{fields}{$field} eq $value;
        }
        else {
            return $stanza if exists $stanza->{fields}{$field};
        }
    }
    return;
}

sub debian_dep_alternatives {
    my ($value) = @_;
    return () unless defined $value;
    my @groups;
    for my $term ( split /,/x, $value ) {
        $term =~ s/\A\s+|\s+\z//gx;
        next unless length $term;
        my @alternatives;
        for my $alt ( split /\|/x, $term ) {
            $alt =~ s/\A\s+|\s+\z//gx;
            my ( $name, $constraint ) =
              $alt =~ /\A([A-Za-z0-9][A-Za-z0-9+._-]*)(?:\s*\(([^)]*)\))?\z/x
              ? ( $1, $2 )
              : ( $alt, undef );
            push @alternatives, { name => $name, constraint => $constraint };
        }
        push @groups, \@alternatives if @alternatives;
    }
    return @groups;
}

sub numeric_version_ge {
    my ( $actual, $required ) = @_;
    my @a   = $actual   =~ /([0-9]+)/gx;
    my @b   = $required =~ /([0-9]+)/gx;
    my $max = @a > @b ? scalar @a : scalar @b;
    for my $index ( 0 .. $max - 1 ) {
        my $actual_part   = $a[$index] // 0;
        my $required_part = $b[$index] // 0;
        return 1 if $actual_part > $required_part;
        return 0 if $actual_part < $required_part;
    }
    return 1;
}

sub dependency_satisfies {
    my ( $field_value, $name, $op, $minimum ) = @_;
    for my $group ( debian_dep_alternatives($field_value) ) {
        for my $alternative ( @{$group} ) {
            next unless $alternative->{name} eq $name;
            if ( !defined $op ) {
                return 1;
            }
            my $constraint = $alternative->{constraint};
            next unless defined $constraint;
            if ( $constraint =~ /\A\s*(>=|<=|=|>>|<<)\s*(\S+)\s*\z/x ) {
                my ( $actual_op, $value ) = ( $1, $2 );
                next unless $actual_op eq $op;
                if ( $op eq '=' ) {
                    return 1 if $value eq $minimum;
                }
                elsif ( $op eq '>=' ) {
                    return 1 if numeric_version_ge( $value, $minimum );
                }
                elsif ( $op eq '<<' ) {
                    return 1 if $actual_op eq '<<' && $value eq $minimum;
                }
            }
        }
    }
    return 0;
}

sub any_alternative_dependency {
    my ( $field_value, $candidates ) = @_;
    for my $candidate ( @{$candidates} ) {
        return 1
          if dependency_satisfies( $field_value, @{$candidate} );
    }
    return 0;
}

sub validate_debian_source {
    my ( $relative, $source ) = @_;
    add_error( $relative, 'Source must be i2pd' )
      unless ( $source->{fields}{Source} // '' ) eq 'i2pd';
    for my $field (
        qw(Maintainer Build-Depends Standards-Version
        Rules-Requires-Root Homepage)
      )
    {
        add_error( $relative, "Source stanza missing $field" )
          unless defined $source->{fields}{$field};
    }
    add_error( $relative,
'Testsuite field is obsolete; declare autopkgtest in debian/tests/control'
    ) if defined $source->{fields}{Testsuite};
    my $build          = $source->{fields}{'Build-Depends'} // '';
    my @required_build = (
        [ 'debhelper-compat',             '=',   '13' ],
        [ 'dh-apparmor',                  undef, undef ],
        [ 'dh-sequence-installsysusers',  undef, undef ],
        [ 'cmake',                        '>=',  '3.24' ],
        [ 'ninja-build',                  undef, undef ],
        [ 'libboost-program-options-dev', '>=',  '1.81' ],
        [ 'libboost-json-dev',            '>=',  '1.81' ],
        [ 'libboost-url-dev',             '>=',  '1.81' ],
        [ 'libminiupnpc-dev',             '>=',  '2.2.6' ],
        [ 'libssl-dev',                   '>=',  '3.0.2' ],
        [ 'libncurses-dev',               undef, undef ],
        [ 'zlib1g-dev',                   undef, undef ],
    );
    for my $requirement (@required_build) {
        add_error(
            $relative,
            "Build-Depends missing $requirement->[0]"
              . (
                defined $requirement->[1]
                ? " ($requirement->[1] $requirement->[2])"
                : ''
              )
        ) unless dependency_satisfies( $build, @{$requirement} );
    }
    add_error( $relative,
        'Build-Depends must include g++ (>= 13) or clang (>= 17)' )
      unless any_alternative_dependency( $build,
        [ [ 'g++', '>=', '13' ], [ 'clang', '>=', '17' ], ] );
    my $standards = $source->{fields}{'Standards-Version'} // '';
    add_error( $relative, 'Standards-Version must be X.Y.Z' )
      unless $standards =~ /\A[0-9]+\.[0-9]+\.[0-9]+\z/x;
    add_error( $relative, 'Rules-Requires-Root must be no' )
      unless ( $source->{fields}{'Rules-Requires-Root'} // '' ) eq 'no';
    return;
}

sub validate_debian_clients {
    my ( $relative, $stanzas, $source ) = @_;
    my $otr     = $DEBIAN_CLIENT_PROFILES{'i2pd-irc-otr'};
    my $openpgp = $DEBIAN_CLIENT_PROFILES{'i2pd-mail-openpgp'};
    # Every client ships an architecture-dependent executable. A provider
    # declared only for an independent build is absent from dpkg-buildpackage -B.
    my @build = map { split /\s*,\s*/x, $source->{fields}{$_} // '' }
      qw(Build-Depends Build-Depends-Arch);
    my @indep = split /\s*,\s*/x, $source->{fields}{'Build-Depends-Indep'} // '';
    for my $dependency (
        "pkgconf $otr $openpgp",
        "libgpgme-dev (>= 1.24.2-3+deb13u1) $openpgp",
        "libotr5-dev (>= 4.1.1) $otr",
        "libgcrypt20-dev $otr"
      )
    {
        my ($name) = split /[ ]/x, $dependency;
        my @terms = grep { /(?:\A|[|]\s*)\Q$name\E\b/x } @build;
        if ( @terms != 1 || $terms[0] ne $dependency
            || grep { /(?:\A|[|]\s*)\Q$name\E\b/x } @indep )
        {
            add_error( $relative,
                "$name has incorrect provider build dependencies" );
        }
    }
    add_error( $relative, 'OpenPGP engine packages are runtime dependencies' )
      if grep { /(?:\A|[|]\s*)(?:libgpgme[0-9]|gnupg|gpg\b|gpgconf)/x } ( @build, @indep );
    my %conflicts = (
        'i2pd-mail'         => 'i2pd-mail-openpgp',
        'i2pd-mail-openpgp' => 'i2pd-mail',
        'i2pd-irc'          => 'i2pd-irc-otr',
        'i2pd-irc-otr'      => 'i2pd-irc',
    );
    for my $name ( sort keys %DEBIAN_CLIENT_PROFILES ) {
        my $stanza = stanza_by_field( $stanzas, 'Package', $name );
        if ( !defined $stanza ) {
            add_error( $relative, "missing Package: $name stanza" );
            next;
        }
        my $fields = $stanza->{fields};
        my $protected = $name eq 'i2pd-mail-openpgp';
        my $arch = $protected ? 'amd64 arm64' : 'any';
        add_error( $relative, "$name requires Architecture: $arch" )
          unless ( $fields->{Architecture} // '' ) eq $arch;
        add_error( $relative, "$name has incorrect Build-Profiles" )
          unless ( $fields->{'Build-Profiles'} // '' ) eq
          $DEBIAN_CLIENT_PROFILES{$name};
        my $depends = '${shlibs:Depends}, ${misc:Depends}';
        $depends .= ', ${openpgp:Depends}, gpg (>= 2.4.6), gpg (<< 3~),'
          . ' gpg-agent (>= 2.4.6), gpg-agent (<< 3~)'
          if $protected;
        if (   ( $fields->{Depends} // '' ) ne $depends
            || exists $fields->{Recommends}
            || exists $fields->{'Pre-Depends'} )
        {
            add_error( $relative,
                "$name has incorrect runtime dependencies" );
        }
        add_error( $relative, "$name must suggest the matching router" )
          unless ( $fields->{Suggests} // '' ) eq 'i2pd (= ${binary:Version})';
        my $other = $conflicts{$name};
        add_error( $relative, "$name must conflict with $other" )
          unless ( $fields->{Conflicts} // '' ) eq $other;
    }
    return;
}

sub validate_debian_daemon {
    my ( $relative, $daemon ) = @_;
    my $pre = $daemon->{fields}{'Pre-Depends'} // '';
    add_error( $relative,
        'i2pd Pre-Depends must include init-system-helpers (>= 1.54~)' )
      unless dependency_satisfies( $pre, 'init-system-helpers', '>=',
        '1.54~' );
    add_error( $relative, 'i2pd Pre-Depends must not include adduser' )
      if dependency_satisfies( $pre, 'adduser', undef, undef );
    my $depends = $daemon->{fields}{Depends} // '';
    add_error( $relative, 'i2pd Depends missing ${perl:Depends}' )
      if index( $depends, '${perl:Depends}' ) < 0;
    add_error( $relative, 'i2pd Depends missing adduser' )
      unless dependency_satisfies( $depends, 'adduser', undef, undef );
    add_error( $relative, 'i2pd Suggests missing apparmor' )
      unless dependency_satisfies( $daemon->{fields}{Suggests} // '',
        'apparmor', undef, undef );
    add_error( $relative, 'i2pd stanza missing Description' )
      unless defined $daemon->{fields}{Description};
    add_error( $relative, 'i2pd Architecture must be any' )
      unless ( $daemon->{fields}{Architecture} // '' ) eq 'any';
    return;
}

sub validate_debian_tui {
    my ( $relative, $tui ) = @_;
    my $depends = $tui->{fields}{Depends} // '';
    add_error( $relative,
        'i2pd-tui Depends must require i2pd (= ${binary:Version})' )
      unless dependency_satisfies( $depends, 'i2pd', '=',
        '${binary:Version}' );
    add_error( $relative, 'i2pd-tui Breaks must declare i2pd (<< 2.61.0-3)' )
      unless dependency_satisfies( $tui->{fields}{Breaks} // '',
        'i2pd', '<<', '2.61.0-3' );
    add_error( $relative,
        'i2pd-tui Replaces must declare i2pd (<< 2.61.0-3)' )
      unless dependency_satisfies( $tui->{fields}{Replaces} // '',
        'i2pd', '<<', '2.61.0-3' );
    return;
}

sub validate_debian_binary_stanzas {
    my ( $relative, $stanzas ) = @_;
    my %seen;
    my $client_package = qr/\bi2pd-(?:mail|irc)\b/x;
    my $provider_package = qr/\blib(?:otr|gcrypt|gpgme)[0-9a-z]*\b/x;
    my $gnupg_package = qr/\bgnupg[0-9]*\b/x;
    my $gpg_package = qr/\b(?:gpg|gpgconf|openpgp:Depends)\b/x;
    for my $stanza ( @{$stanzas} ) {
        next unless defined $stanza->{fields}{Package};
        my $package = $stanza->{fields}{Package};
        add_error( $relative, "duplicate binary package $package" )
          if $seen{$package}++;
        next if exists $DEBIAN_CLIENT_PROFILES{$package};
        add_error( $relative, "unexpected binary package $package" )
          unless $package eq 'i2pd' || $package eq 'i2pd-tui';
        add_error( $relative, "$package must be built with every profile" )
          if exists $stanza->{fields}{'Build-Profiles'};
        for my $field (qw(Pre-Depends Depends Recommends)) {
            my $value = $stanza->{fields}{$field} // '';
            add_error( $relative,
                "$package must not pull in a client or provider" )
              if $value =~ $client_package
              || $value =~ $provider_package
              || $value =~ $gnupg_package
              || $value =~ $gpg_package;
        }
    }
    return;
}

sub validate_debian_control {
    my ( $relative, $text ) = @_;
    my $stanzas = parse_debian_control( $relative, $text );
    my $source  = stanza_by_field( $stanzas, 'Source' );
    if ( !defined $source ) {
        add_error( $relative, 'missing Source stanza' );
        return;
    }
    validate_debian_source( $relative, $source );
    validate_debian_clients( $relative, $stanzas, $source );

    my $daemon = stanza_by_field( $stanzas, 'Package', 'i2pd' );
    my $tui    = stanza_by_field( $stanzas, 'Package', 'i2pd-tui' );
    add_error( $relative, 'missing Package: i2pd stanza' )
      if !defined $daemon;
    add_error( $relative, 'missing Package: i2pd-tui stanza' )
      if !defined $tui;
    validate_debian_daemon( $relative, $daemon ) if defined $daemon;
    validate_debian_tui( $relative, $tui ) if defined $tui;
    validate_debian_binary_stanzas( $relative, $stanzas );
    return $stanzas;
}

sub validate_changelog_header {
    my ( $relative, $first, $version, $maintainer ) = @_;
    add_error( $relative,
        "first entry package is $first->{package}, expected i2pd" )
      unless $first->{package} eq 'i2pd';
    add_error( $relative,
        "first entry version $first->{version} does not match $version" )
      unless $first->{version} =~ /\A\Q$version\E-[1-9][0-9]*\z/x;
    my %urgency = map { $_ => 1 } qw(low medium high emergency critical);
    add_error( $relative,
        "first entry urgency '$first->{urgency}' is not recognized" )
      unless $urgency{ lc $first->{urgency} };
    if (   defined $maintainer
        && defined $first->{maintainer}
        && $first->{maintainer} ne $maintainer )
    {
        add_error( $relative,
"first entry maintainer is '$first->{maintainer}', expected Maintainer '$maintainer'"
        );
    }
    return;
}

sub validate_debian_changelog {
    my ( $relative, $text, $version, $maintainer ) = @_;
    my @entries;
    my $current;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        if (
            $line =~ /\A(\S+)[ ]\(([^()]+)\)[ ]([^;]+);[ ]urgency=(\S+)\s*\z/x )
        {
            if ( defined $current && !defined $current->{date} ) {
                add_error( $relative,
"entry starting at line $current->{line} has no signature line"
                );
            }
            $current = {
                package      => $1,
                version      => $2,
                distribution => $3,
                urgency      => $4,
                line         => $line_no,
            };
            push @entries, $current;
            next;
        }
        if (   defined $current
            && $line =~ /\A[ ]--[ ](.+?)\s{2,}(.+)\z/x
            && !defined $current->{date} )
        {
            $current->{maintainer} = $1;
            $current->{date}       = $2;
            next;
        }
    }
    if ( !@entries ) {
        add_error( $relative, 'no changelog entries found' );
        return;
    }
    for my $entry (@entries) {
        add_error( $relative,
            "entry at line $entry->{line} has no signature line" )
          unless defined $entry->{date};
        if ( $entry->{date} ) {
            my $date     = $entry->{date};
            my $day_name = qr/Mon|Tue|Wed|Thu|Fri|Sat|Sun/x;
            my $month_name =
              qr/Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec/x;
            my $calendar =
              qr/($day_name),[ ]([0-9]{1,2})[ ]($month_name)[ ]([0-9]{4})/x;
            my $clock = qr/[0-9]{2}:[0-9]{2}:[0-9]{2}[ ][+-][0-9]{4}/x;
            my ( $weekday, $day, $month, $year ) =
              $date =~ /\A${calendar}[ ]$clock\z/x;

            if ( !defined $weekday ) {
                add_error( $relative,
                    "entry at line $entry->{line} has invalid RFC date '$date'"
                );
            }
            elsif ( $entry->{line} == $entries[0]{line} ) {
                my ( $ok, $error ) =
                  validate_calendar_parts( $weekday, $month, $day + 0,
                    $year + 0 );
                add_error( $relative, "top entry date is invalid: $error" )
                  unless $ok;
            }
        }
        add_error( $relative,
            "entry at line $entry->{line} has urgency UNRELEASED" )
          if $entry->{distribution} =~ /UNRELEASED/x;
    }
    validate_changelog_header( $relative, $entries[0], $version, $maintainer );

    return \@entries;
}

sub parse_install_manifest {
    my ( $relative, $text ) = @_;
    my @entries;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = strip_hash_comment($raw_line);
        $line =~ s/\A\s+|\s+\z//gx;
        next unless length $line;
        my @tokens      = split /\s+/x, $line;
        my $source      = $tokens[0];
        my $destination = defined $tokens[1] ? $tokens[1] : '';
        push @entries,
          {
            line        => $line_no,
            source      => $source,
            destination => $destination,
            tokens      => \@tokens,
          };
    }
    return \@entries;
}

sub manifest_has_source {
    my ( $entries, $source, $destination ) = @_;
    for my $entry ( @{$entries} ) {
        next unless $entry->{source} eq $source;
        return 1
          if !defined $destination
          || $entry->{destination} eq $destination;
    }
    return 0;
}

sub parse_make_rules {
    my ( $relative, $text ) = @_;
    my %targets;
    my $target;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        if ( $line =~ /\A\s*\#/x ) {
            next;
        }
        if (   $line =~ /\A([^\s\#][^:]*):(?:\s*(.*))?\z/x
            && $line !~ /\Aexport\s/x )
        {
            my ( $names, $rest ) = ( $1, $2 // '' );
            $names =~ s/\s+\z//x;
            $target = $names;
            push @{ $targets{$target} }, $rest if length $rest;
            next;
        }
        if ( $line =~ /\A\t(.*)\z/x && defined $target ) {
            push @{ $targets{$target} }, $1;
            next;
        }
        if ( $line =~ /\A(?:export\s+)?[A-Za-z_][A-Za-z0-9_]*\s*[:+]?=/x ) {
            next;
        }
        if ( $line =~ /\A\s*\z/x ) {
            next;
        }
    }
    return \%targets;
}

sub validate_debian_daemon_entries {
    my ($entries) = @_;
    my $desktop_metadata_entry =
      qr{applications/openi2pd[.]desktop}x;
    my $metainfo_metadata_entry =
      qr{metainfo/openi2pd[.]metainfo[.]xml}x;
    my $desktop_metadata_path = qr{
        \A.?/?
        usr/share/
        (?: $desktop_metadata_entry | $metainfo_metadata_entry )\z
    }x;
    for my $required (
        qw(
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
        ),
        map { "usr/share/man/man1/$_.1" } @NATIVE_TOOLS
      )
    {
        add_error( 'debian/i2pd.install',
            "missing required payload entry $required" )
          unless manifest_has_source( $entries, $required );
    }
    for my $entry ( @{$entries} ) {
        if (   $entry->{source} eq 'docs'
            || $entry->{source} eq 'assets/branding' )
        {
            add_error( 'debian/i2pd.install',
"line $entry->{line}: unfiltered source tree $entry->{source} must not be installed"
            );
        }
        if ( $entry->{source} =~ /CC-BY-SA-4[.]0/x ) {
            add_error( 'debian/i2pd.install',
                "line $entry->{line}: standalone CC notice is forbidden" );
        }
        if (   $entry->{source} eq 'openi2pd.desktop'
            || $entry->{source} eq 'openi2pd.metainfo.xml'
            || $entry->{source} =~ $desktop_metadata_path )
        {
            add_error( 'debian/i2pd.install',
"line $entry->{line}: daemon package must not own the TUI desktop metadata"
            );
        }
        if ( $entry->{source} =~ /i2pd-tui[.]1\z/x ) {
            add_error( 'debian/i2pd.install',
"line $entry->{line}: daemon package must not own the TUI man page"
            );
        }
    }
    add_error( 'debian/i2pd.install',
'missing AppArmor profile payload contrib/apparmor/usr.bin.i2pd -> etc/apparmor.d'
      )
      unless manifest_has_source( $entries,
        'contrib/apparmor/usr.bin.i2pd',
        'etc/apparmor.d' );
    return;
}

sub validate_debian_tui_entries {
    my ($entries) = @_;
    for my $required (
        qw(
        usr/bin/i2pd-tui
        usr/share/man/man1/i2pd-tui.1
        usr/share/applications/openi2pd.desktop
        usr/share/metainfo/openi2pd.metainfo.xml
        usr/share/icons/hicolor/scalable/apps/openi2pd.svg
        usr/share/icons/hicolor/256x256/apps/openi2pd.png
        )
      )
    {
        add_error( 'debian/i2pd-tui.install',
            "missing required payload entry $required" )
          unless manifest_has_source( $entries, $required );
    }
    return;
}

sub validate_debian_separate_clients {
    my ( $daemon_entries, $tui_entries ) = @_;
    for my $base ( [ 'i2pd', $daemon_entries ], [ 'i2pd-tui', $tui_entries ] ) {
        my ( $name, $entries ) = @{$base};
        next unless defined $entries;
        for my $entry ( @{$entries} ) {
            add_error( "debian/$name.install",
                "line $entry->{line}: optional clients need separate packages" )
              if $entry->{source} =~ m{(?:\A|/)i2pd-(?:mail|irc)(?:[.]1)?\z}x;
        }
    }
    for my $name ( sort keys %DEBIAN_CLIENT_PROFILES ) {
        my $path = "debian/$name.install";
        my $text = read_required($path);
        next unless defined $text;
        my $entries = parse_install_manifest( $path, $text );
        ( my $binary = $name ) =~ s/-(?:otr|openpgp)\z//x;
        my @expected = (
            "usr/bin/$binary",
            "usr/share/man/man1/$binary.1",
            "NOTICE usr/share/doc/$name",
        );
        my @actual = map { join ' ', @{ $_->{tokens} } } @{$entries};
        add_error( $path, 'expected only the client binary, manual and NOTICE' )
          unless join( "\n", sort @actual ) eq join( "\n", sort @expected );
    }
    return;
}

sub validate_debian_payload {
    my $daemon_install = read_required('debian/i2pd.install');
    my $tui_install    = read_required('debian/i2pd-tui.install');
    my $daemon_entries;
    my $tui_entries;
    if ( defined $daemon_install ) {
        $daemon_entries =
          parse_install_manifest( 'debian/i2pd.install', $daemon_install );
        validate_debian_daemon_entries($daemon_entries);
    }
    if ( defined $tui_install ) {
        $tui_entries =
          parse_install_manifest( 'debian/i2pd-tui.install', $tui_install );
        validate_debian_tui_entries($tui_entries);
    }
    validate_debian_separate_clients( $daemon_entries, $tui_entries );
    return;
}

sub validate_debian_rules {
    my $rules = read_required($DEBIAN_RULES);
    if ( defined $rules ) {
        check_no_python_or_inline( $DEBIAN_RULES, $rules, 'makefile' );
        my $targets = parse_make_rules( $DEBIAN_RULES, $rules );
        my %commands;
        for my $target ( keys %{$targets} ) {
            $commands{$target} = join "\n", @{ $targets->{$target} };
        }
        my $install_policy = qr{\binstall\s+-D\s+-m\s+0644\s+debian/i2pd[.]}x;
        my $policy_root    = qr{\\\s*debian/i2pd/usr/lib}x;
        my $policy_file    = qr{[.]d/i2pd[.]conf\b}x;
        my @required_commands = (
            [
                'override_dh_auto_configure',
                qr/\bsh\s+debian\/build-driver[.]sh\s+configure\b/x
            ],
            [
                'override_dh_auto_build',
                qr/\bsh\s+debian\/build-driver[.]sh\s+build\b/x
            ],
            [
                'override_dh_auto_clean',
                qr/\bsh\s+debian\/build-driver[.]sh\s+clean\b/x
            ],
            [
                'override_dh_auto_install',
                qr/\bsh\s+debian\/build-driver[.]sh\s+install\b/x
            ],
            [ 'override_dh_install', qr/\bdh_install\b/x ],
            [
                'override_dh_install',
                qr/\bdh_apparmor\s+--profile-name=usr[.]bin[.]i2pd\s+-pi2pd\b/x
            ],
            [ 'override_dh_installinit', qr/\bdh_installinit\b/x ],
            [
                'override_dh_installsysusers',
qr{${install_policy}sysusers\s+$policy_root/sysusers$policy_file}x
            ],
            [ 'override_dh_installsystemd', qr/\bdh_installsystemd\b/x ],
            [
                'override_dh_installtmpfiles',
qr{${install_policy}tmpfiles\s+$policy_root/tmpfiles$policy_file}x
            ],
            [ 'override_dh_dwz',     qr/\bdh_dwz\s+--no-dwz-multifile\b/x ],
            [ 'override_dh_missing', qr/\bdh_missing\s+--fail-missing\b/x ],
        );
        for my $required (@required_commands) {
            my ( $target, $pattern ) = @{$required};
            add_error( $DEBIAN_RULES, "missing target $target" )
              unless exists $targets->{$target};
            add_error( $DEBIAN_RULES,
                "target $target does not run the required command" )
              unless defined $commands{$target}
              && $commands{$target} =~ $pattern;
        }
        add_error( $DEBIAN_RULES,
'override_dh_installtmpfiles must install the static policy directly, not call dh_installtmpfiles'
          )
          if defined $commands{override_dh_installtmpfiles}
          && $commands{override_dh_installtmpfiles} =~
          /\bdh_installtmpfiles\b/x;
        add_error( $DEBIAN_RULES,
'override_dh_installsysusers must install the static policy directly, not call dh_installsysusers'
          )
          if defined $commands{override_dh_installsysusers}
          && $commands{override_dh_installsysusers} =~
          /\bdh_installsysusers\b/x;
        add_error( $DEBIAN_RULES,
            'override_dh_installsystemd must not pass --no-start' )
          if defined $commands{override_dh_installsystemd}
          && $commands{override_dh_installsystemd} =~
          /\bdh_installsystemd\b[^\n]*--no-start\b/x;
        add_error( $DEBIAN_RULES, 'rules must not invoke Python or dh_python3' )
          if $rules =~ /\b(?:dh_python3|python[0-9.]*)\b/x;
    }
    add_error( $DEBIAN_RULES,
        'debian/rules must not call dh_apparmor on the TUI profile' )
      if defined $rules
      && $rules =~ /dh_apparmor\s+--profile-name=usr[.]bin[.]i2pd-tui\b/x
      && $rules !~ /usr[.]bin[.]i2pd-tui\s+-pi2pd-tui\b/x;
    return;
}

sub validate_debian_driver {
    my $driver = read_required($DEBIAN_DRIVER);
    if ( defined $driver ) {
        check_no_python_or_inline( $DEBIAN_DRIVER, $driver, 'shell' );
        for my $required (
            qw(
            -DI2PD_INSTALL_DOCS=ON
            -DI2PD_INSTALL_CONFIG=ON
            -DI2PD_OPENSSL_EXPECT=OpenSSL
            -DI2PD_SERVICE_MANAGER=none
            ),
            'dpkg-buildflags --get CFLAGS',
            'dpkg-buildflags --get CPPFLAGS',
            'dpkg-buildflags --get CXXFLAGS',
            'dpkg-buildflags --get LDFLAGS',
            'DEB_BUILD_OPTIONS',
            'parallel=*)',
            'multiple parallel counts in DEB_BUILD_OPTIONS'
          )
        {
            add_error( $DEBIAN_DRIVER, "missing required setting $required" )
              if index( $driver, $required ) < 0;
        }
        add_error( $DEBIAN_DRIVER, 'build driver must not download sources' )
          if $driver =~ /\b(?:curl|wget)\b/x;
    }
    return;
}

sub validate_debian_smoke {
    my $smoke = read_required('debian/tests/smoke');
    if ( defined $smoke ) {
        check_no_python_or_inline( 'debian/tests/smoke', $smoke, 'shell' );
        my $profile_path      = qr{/etc/apparmor[.]d/usr[.]bin[.]i2pd\b}x;
        my $appstream_metadata =
          qr{/usr/share/metainfo/openi2pd[.]metainfo[.]xml\b}x;
        my $appstream_check =
          qr{require_file\s+$appstream_metadata}x;
        my @required_patterns = (
            [
                qr/require_file\s+$profile_path/x,
                'installed AppArmor profile check'
            ],
            [
                qr/apparmor_parser\s+-Q\s+-T\s+$profile_path/x,
                'AppArmor profile syntax check'
            ],
            [ qr/desktop-file-validate\b/x, 'desktop entry validation' ],
            [ $appstream_check, 'AppStream metadata check' ],
            [ qr/appstreamcli\s+validate\b/x, 'AppStream metadata validation' ],
            [
                qr/require_document\s+\/usr\/share\/doc\/i2pd\/README\.md\b/x,
                'README documentation check'
            ],
            [
                qr/\/usr\/share\/doc\/i2pd\/changelog\.gz\b/x,
                'compressed upstream changelog check'
            ],
        );
        for my $item (@required_patterns) {
            add_error( 'debian/tests/smoke', "missing $item->[1]" )
              unless $smoke =~ $item->[0];
        }
        add_error( 'debian/tests/smoke',
            'must exercise the Lintian/tools licence payload' )
          unless $smoke =~ /LICENSE[.]i2pd-tools/x;
    }
    return;
}

sub validate_debian_autopkgtest {
    my $tests_control = read_required('debian/tests/control');
    if ( defined $tests_control ) {
        my $tests_stanzas =
          parse_debian_control( 'debian/tests/control', $tests_control );
        my ($smoke_stanza) = grep {
            defined $_->{fields}{Tests}
              && $_->{fields}{Tests} =~ /\bsmoke\b/x
        } @{$tests_stanzas};
        if ( !defined $smoke_stanza ) {
            add_error( 'debian/tests/control',
                'missing DEP-8 Tests: smoke stanza' );
        }
        else {
            my $depends = $smoke_stanza->{fields}{Depends} // '';
            add_error( 'debian/tests/control',
                'smoke must not require profile-only packages' )
              if $depends =~ /(?:\x40|\bi2pd-(?:mail|irc)\b)/x;
            for my $dependency (
                qw(i2pd i2pd-tui perl openssl apparmor-utils desktop-file-utils systemd)
              )
            {
                add_error( 'debian/tests/control',
                    "smoke Depends missing $dependency" )
                  unless dependency_satisfies( $depends, $dependency, undef,
                    undef );
            }
            add_error( 'debian/tests/control',
                'smoke Restrictions must include allow-stderr' )
              unless ( $smoke_stanza->{fields}{Restrictions} // '' ) =~
              /\ballow-stderr\b/x;
        }
    }
    return;
}

sub validate_debian_copyright {
    my $copyright = read_required('debian/copyright');
    if ( defined $copyright ) {
        my $stanzas   = parse_debian_control( 'debian/copyright', $copyright );
        my $has_bsd   = 0;
        my $has_files = 0;
        my $has_apache_wrapper           = 0;
        my $has_apache_license_paragraph = 0;
        for my $stanza ( @{$stanzas} ) {
            my $files   = $stanza->{fields}{Files};
            my $license = $stanza->{fields}{License} // '';
            $has_files = 1 if defined $files;
            $has_bsd   = 1 if $license =~ /\bBSD-3-Clause\b/x;
            if (   defined $files
                && $files   =~ m{\A\s*android/gradle/wrapper/\*\s*\z}x
                && $license =~ /\bApache-2[.]0\b/x )
            {
                $has_apache_wrapper = 1;
            }
            if ( !defined $files && $license =~ /\AApache-2[.]0\b/x ) {
                $has_apache_license_paragraph = 1;
            }
        }
        add_error( 'debian/copyright', 'missing DEP-5 Files stanzas' )
          unless $has_files;
        add_error( 'debian/copyright', 'missing BSD-3-Clause License field' )
          unless $has_bsd;
        add_error( 'debian/copyright',
            'missing Apache-2.0 Files stanza for android/gradle/wrapper/*' )
          unless $has_apache_wrapper;
        add_error( 'debian/copyright',
            'missing stand-alone License: Apache-2.0 paragraph' )
          unless $has_apache_license_paragraph;
        add_error( 'debian/copyright',
            'must not retain the removed CC-BY-SA-4.0 notice' )
          if $copyright =~ /CC-BY-SA-4[.]0/x;
    }
    return;
}

sub validate_debian {
    my ($version) = @_;
    my $control = read_required($DEBIAN_CONTROL);
    my $control_stanzas;
    if ( defined $control ) {
        $control_stanzas = validate_debian_control( $DEBIAN_CONTROL, $control );
        check_no_python_or_inline( $DEBIAN_CONTROL, $control, 'control' );
    }
    my $maintainer;
    if ( defined $control_stanzas ) {
        my $source = stanza_by_field( $control_stanzas, 'Source' );
        $maintainer = $source->{fields}{Maintainer} if defined $source;
    }

    my $changelog = read_required($DEBIAN_CHANGELOG);
    validate_debian_changelog( $DEBIAN_CHANGELOG, $changelog, $version,
        $maintainer )
      if defined $changelog;

    validate_debian_payload();
    validate_debian_rules();

    validate_debian_driver();
    validate_debian_smoke();

    validate_debian_autopkgtest();
    validate_debian_copyright();

    my $format = read_required('debian/source/format');
    if ( defined $format ) {
        add_error( 'debian/source/format', 'source format must be 3.0 (quilt)' )
          unless $format =~ /\A\s*3[.]0\s*\(quilt\)\s*\z/x;
    }
    return;
}

sub parse_spec_fields {
    my ( $relative, $text ) = @_;
    my %fields;
    my %counts;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        next if $line =~ /\A\s*\#/x;
        if ( $line =~ /\A([A-Za-z][A-Za-z0-9-]*):[ \t]*(.*?)[ \t]*\z/x ) {
            my ( $name, $value ) = ( $1, $2 );
            next
              unless $name =~
              /\A(?:Name|Version|Release|License|Source0|Source1)\z/x;
            $counts{$name}++;
            $fields{$name} = $value;
            $fields{"${name}_line"} = $line_no;
        }
    }
    for my $name ( keys %counts ) {
        add_error( $relative, "duplicate $name field" ) if $counts{$name} > 1;
    }
    return \%fields;
}

sub parse_rpm_sections {
    my ( $relative, $text ) = @_;
    my %sections;
    my $current;
    my $line_no = 0;
    my @section_headers =
      qw(prep build install check files changelog description package
      pre post preun postun posttrans pretrans preuntrans postuntrans
      generate_buildrequires);
    my $header_re = join '|', map { quotemeta } @section_headers;

    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        if ( $line =~ /\A%($header_re)(?:\s+(.*?))?\s*\z/x ) {
            my ( $kind, $argument ) = ( $1, $2 // '' );
            $argument =~ s/\s+\z//x;
            my $name = length $argument ? "$kind $argument" : $kind;
            $current = $name;
            push @{ $sections{$current} }, '' unless exists $sections{$current};
            next;
        }
        if ( defined $current ) {
            push @{ $sections{$current} }, $line;
        }
    }
    return \%sections;
}

sub validate_rpm_license {
    my ( $relative, $text, $fields, $is_static ) = @_;
    my $license = $fields->{License} // '';
    if ($is_static) {
        add_error( $relative,
'static License must be the bundled aggregated expression including BSD-3-Clause, Apache-2.0 and BSL-1.0'
          )
          unless $license =~ /\bBSD-3-Clause\b/x
          && $license     =~ /\bApache-2[.]0\b/x
          && $license     =~ /\bBSL-1[.]0\b/x
          && $license     =~ /\bAND\b/x;
    }
    else {
        add_error( $relative, 'License must be BSD-3-Clause' )
          unless $license eq 'BSD-3-Clause';
    }
    add_error( $relative, 'spec must not retain CC-BY-SA-4.0' )
      if $text =~ /CC-BY-SA-4[.]0/x;
    return;
}

sub validate_rpm_git_source {
    my ( $relative, $text, $fields, $name ) = @_;
    add_error( $relative, 'Name must be i2pd-git' )
      unless $name eq 'i2pd-git';
    add_error( $relative, 'git Release must be git%{git_hash}%{?dist}' )
      unless ( $fields->{Release} // '' ) =~ /\Agit%\{git_hash\}%\{\?dist\}\z/x;
    add_error( $relative, 'git Source0 must be the archive/%{git_hash} source' )
      unless ( $fields->{Source0} // '' ) eq
      "$project_url/archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz";
    add_error( $relative,
        'git recipe must not declare Source1/source.sha256 checksum' )
      if exists $fields->{Source1}
      || $text =~ /%\{SOURCE1\}/x
      || $text =~ /\bsource[.]sha256\b/x;
    add_error( $relative, 'git recipe must reject an undefined git_hash' )
      unless $text =~ /%\{!\?git_hash:%\{error:/x;
    return;
}

sub validate_rpm_stable_source {
    my ( $relative, $fields, $sections, $name ) = @_;
    add_error( $relative, 'Name must be i2pd' )
      unless $name eq 'i2pd';
    add_error( $relative, 'stable Release must be 1%{?dist}' )
      unless ( $fields->{Release} // '' ) =~ /\A1%\{\?dist\}\z/x;
    add_error( $relative,
        'stable Source0 must be the published release archive URL' )
      unless ( $fields->{Source0} // '' ) eq
"$project_url/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz";
    add_error( $relative, 'stable Source1 must be source.sha256' )
      unless ( $fields->{Source1} // '' ) eq 'source.sha256';
    my $prep = join "\n", @{ $sections->{prep} // [] };
    add_error( $relative,
        'stable %prep must verify source.sha256 with sha256sum -c' )
      unless $prep =~ /sha256sum\s+-c\s+"%\{SOURCE1\}"/x;
    add_error( $relative,
'stable %prep must verify the source archive contains SELinux policy and documentation files'
      )
      unless $prep =~ /contrib\/selinux\/openi2pd[.]te/x
      && $prep =~ /docs\/packaging\/SELINUX[.]md/x;
    return;
}

sub validate_rpm_sections {
    my ( $relative, $sections, $is_static ) = @_;
    for my $pkg_line ( keys %{$sections} ) {
        next unless $pkg_line =~ /\Apackage\s+(\S+)\z/x;
        my $pkg = $1;
        add_error( $relative, "forbidden libs/devel/snark subpackage $pkg" )
          if $pkg =~ /\A(?:libs|devel|snark)\z/x;
    }
    if ( !$is_static ) {
        for my $pkg (qw(tui tools selinux doc)) {
            for my $kind (qw(package description files)) {
                my $key = "$kind $pkg";
                add_error( $relative, "missing %$kind $pkg section" )
                  unless exists $sections->{$key};
            }
        }
        add_error( $relative, 'missing main %files section' )
          unless exists $sections->{files};
    }
    return;
}

sub validate_rpm_scriptlet_bodies {
    my ( $relative, $sections ) = @_;
    for my $section_name ( keys %{$sections} ) {
        my $scriptlet = qr/(?:pre|post)(?:un)?(?:trans)?/x;
        next unless $section_name =~ /\A(files|$scriptlet)(?:\s|$)/x;
        my $kind = $1;
        my $body = join "\n", @{ $sections->{$section_name} };
        if ( $kind eq 'files' ) {
            for my $line ( split /\n/x, $body ) {
                next if $line =~ /\A\s*\#/x || $line !~ /\S/x;
                next if $line =~ /\A\s*%ghost\b/x;
                add_error( $relative,
                    "%files$section_name owns /var payload: $line" )
                  if $line =~ /%\{_sharedstatedir\}/x
                  || $line =~ /%\{_localstatedir\}/x
                  || $line =~ m{(?:\A|\s)/var/(?:lib|log|run|i2pd)\b}x
                  || $line =~ /%dir\s+%attr\(0700,i2pd,i2pd\)/x;
            }
        }
        else {
            add_error( $relative,
                "%$kind scriptlet must not create users or groups" )
              if $body =~ /\b(?:useradd|groupadd)\b/x;
            add_error( $relative,
                "%$kind scriptlet must not call systemctl directly" )
              if $body =~ /\bsystemctl\s+/x;
        }
    }
    return;
}

sub validate_rpm_service {
    my ( $relative, $sections, $text ) = @_;
    my $all_scriptlets = join "\n", map { join "\n", @{ $sections->{$_} } }
      grep { /\A(?:post|preun|postun)(?:\s|$)/x } keys %{$sections};
    add_error( $relative,
        'systemd scriptlets must use %systemd_post/preun/postun macros' )
      unless $all_scriptlets =~ /%systemd_post\s+i2pd[.]service/x
      && $all_scriptlets =~ /%systemd_preun\s+i2pd[.]service/x
      && $all_scriptlets =~ /%systemd_postun_with_restart\s+i2pd[.]service/x;
    add_error( $relative,
        'package must create tmpfiles through the systemd macro' )
      unless $all_scriptlets =~ /%tmpfiles_create\s+i2pd[.]conf\b/x;
    add_error( $relative,
        'package must not invoke the removed %{_tmpfilesdir}/openi2pd.conf name'
      )
      if $text =~ /%\{_tmpfilesdir\}\/openi2pd[.]conf\b/x
      || $text =~ /%\{_sysusersdir\}\/openi2pd[.]conf\b/x;
    add_error( $relative, 'spec must not call systemctl directly' )
      if $text =~ /^\s*systemctl\s+/mx;
    return;
}

sub validate_rpm_selinux {
    my ( $relative, $text, $is_static ) = @_;
    if ( !$is_static && $text =~ /^%post\s+selinux\b/mx ) {
        for my $runtime_requirement (
            'Requires(postun): policycoreutils-python-utils',
            'Requires(postun): libselinux-utils',
          )
        {
            add_error( $relative,
                "SELinux subpackage missing $runtime_requirement" )
              unless $text =~ /^\Q$runtime_requirement\E\s*$/mx;
        }
        add_error( $relative,
'SELinux %post must preserve %selinux_modules_install failure status before port labeling'
        ) unless $text =~ /%selinux_modules_install\s+.*?\|\|\s+exit\s+\$\?/x;
        my $modules_install_index = index( $text, '%selinux_modules_install' );
        my $first_port_label_index =
          index( $text, 'openi2pd_label_port tcp 4444' );
        add_error( $relative,
'SELinux %post must run %selinux_modules_install before port labeling'
          )
          if $modules_install_index < 0
          || $first_port_label_index < 0
          || $modules_install_index > $first_port_label_index;
        add_error( $relative,
'SELinux install must compress the policy with bzip2 -c into buildroot'
          )
          unless $text =~
          /bzip2\s+-9\s+-c\s+contrib\/selinux\/%\{modulename\}[.]pp/x;
        add_error( $relative,
            'SELinux install must not destructively bzip2 the source tree' )
          if $text =~ /^\s*bzip2\s+-9\s+contrib\/selinux\//mx;
    }
    return;
}

sub rpm_tui_entries {
    my ($text) = @_;
    my ($tui_files) = $text =~ /^%files\s+tui\s*\n(.*?)(?=^%files\b|\z)/msx;
    my %entries;
    for my $line ( split /\n/x, $tui_files // '' ) {
        $line =~ s/\A\s+//x;
        $line =~ s/\s+\z//x;
        $entries{$line} = 1 if length $line;
    }
    return %entries;
}

sub validate_rpm_payload {
    my ( $relative, $text, $is_static ) = @_;
    add_error( $relative, 'missing %license markings' )
      unless $text =~ /%license\s+/x;
    add_error( $relative, 'license/notice install missing' )
      unless $text =~ /\bLICENSE\b/x && $text =~ /\bNOTICE\b/x;
    if ($is_static) {
        add_error( $relative,
            'static spec must package BUNDLED-NOTICES as a license' )
          unless $text =~
          /%license\s+%\{_licensedir\}\/i2pd\/BUNDLED-NOTICES\b/x
          || $text =~
          /%license\s+\/usr\/share\/licenses\/i2pd\/BUNDLED-NOTICES\b/x;
        add_error( $relative,
            'static spec must ship sysusers policy as i2pd.conf' )
          unless $text =~ /%\{_sysusersdir\}\/i2pd[.]conf\b/x;
        add_error( $relative,
            'static spec must ship tmpfiles policy as i2pd.conf' )
          unless $text =~ /%\{_tmpfilesdir\}\/i2pd[.]conf\b/x;
    }
    else {
        add_error( $relative,
            'RPM must package tools LICENSE under licensedir' )
          unless $text =~ /tools\/LICENSE/x
          && $text =~ /%\{_licensedir\}\/%\{name\}-tools\/LICENSE/x;
        my %tui_entries = rpm_tui_entries($text);
        add_error( $relative,
'RPM must package desktop entry, AppStream metadata and scalable icon in TUI %files'
          )
          unless $tui_entries{'%{_datadir}/applications/openi2pd.desktop'}
          && $tui_entries{'%{_datadir}/metainfo/openi2pd.metainfo.xml'}
          && $tui_entries{'%{_datadir}/icons/hicolor/scalable/apps/openi2pd.svg'};
        add_error( $relative,
'RPM %check must validate AppStream metadata when appstreamcli is available'
          )
          unless $text =~ /command\s+-v\s+appstreamcli\b/x
          && $text =~ /appstreamcli\s+validate\s+--no-net\b/x;
        add_error( $relative, 'RPM %doc must not collide on tools/LICENSE' )
          if $text =~ /%doc\s+LICENSE\s+NOTICE\s+README[.]md\s+tools\/LICENSE/x;
    }
    return;
}

sub validate_rpm_spec {
    my ( $relative, $text, $version, $is_git, $is_static ) = @_;
    check_no_python_or_inline( $relative, $text, 'recipe' );
    my $fields   = parse_spec_fields( $relative, $text );
    my $sections = parse_rpm_sections( $relative, $text );

    validate_rpm_license( $relative, $text, $fields, $is_static );

    if ($is_static) {
        add_error( $relative, 'static Version must remain %{ver}' )
          unless ( $fields->{Version} // '' ) eq '%{ver}';
        add_error( $relative, 'static Release must remain %{rel}' )
          unless ( $fields->{Release} // '' ) eq '%{rel}';
        add_error( $relative, 'static Source0 must be i2pd-%{_target_cpu}' )
          unless ( $fields->{Source0} // '' ) eq 'i2pd-%{_target_cpu}';
    }
    else {
        add_error( $relative, 'Version must match version.h' )
          unless ( $fields->{Version} // '' ) eq $version;
        my $name = $fields->{Name} // '';
        if ($is_git) {
            validate_rpm_git_source( $relative, $text, $fields, $name );
        }
        else {
            validate_rpm_stable_source( $relative, $fields, $sections, $name );
        }
    }

    validate_rpm_sections( $relative, $sections, $is_static );
    validate_rpm_scriptlet_bodies( $relative, $sections );

    validate_rpm_service( $relative, $sections, $text );
    validate_rpm_selinux( $relative, $text, $is_static );

    validate_rpm_payload( $relative, $text, $is_static );

    if ( !$is_static ) {
        for my $token (
            '%bcond_with openpgp',
            '%if %{with openpgp} && %{without mail}',
            '%{error:--with openpgp requires --with mail}',
            "%if %{with openpgp}\nBuildRequires: pkgconfig(gpgme) >= 2.3.1\nBuildRequires: pkgconfig(gpgme) < 3\nBuildRequires: gnupg2 >= 2.4.6\nBuildRequires: gnupg2 < 3\n%endif",
            '%if %{with mail} && %{without openpgp}',
            "%if %{with mail} && %{with openpgp}\n%package mail-openpgp\n",
            "Requires: gnupg2 >= 2.4.6\nRequires: gnupg2 < 3",
            'Conflicts: %{name}-mail',
            'Conflicts: %{name}-mail-openpgp',
            "%if %{with mail} && %{with openpgp}\n%files mail-openpgp\n%license LICENSE NOTICE\n%{_bindir}/i2pd-mail\n%{_mandir}/man1/i2pd-mail.1*\n%endif",
            '-DI2PD_WITH_OPENPGP=%{with openpgp}',
            '%if %{with irc} || %{with openpgp}',
            '-DCMAKE_EXPORT_COMPILE_COMMANDS=%{compile_commands}',
            q{grep -Fq 'I2PD_HAVE_OPENPGP=1' "%{_vpath_builddir}/compile_commands.json"},
            q{grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' "%{_vpath_builddir}/compile_commands.json"},
            'test "$openpgp_status" -eq 0',
            'test "$import_status" -eq 0',
          )
        {
            require_token( $relative, $text, $token,
                'RPM OpenPGP provider contract' );
        }
        add_error( $relative,
            'RPM specs must switch OpenPGP through the build conditional only' )
          if index( $text, '-DI2PD_WITH_OPENPGP=ON' ) >= 0;
    }

    return $fields;
}

sub extract_between {
    my ( $text, $start, $end ) = @_;
    my $start_index = index( $text, $start );
    return if $start_index < 0;
    my $end_index = index( $text, $end, $start_index + length($start) );
    return if $end_index < 0;
    return substr( $text, $start_index, $end_index - $start_index );
}

sub validate_rpm {
    my ($version) = @_;
    my $stable = read_required($RPM_STABLE);
    validate_rpm_spec( $RPM_STABLE, $stable, $version, 0, 0 )
      if defined $stable;
    my $git = read_required($RPM_GIT);
    validate_rpm_spec( $RPM_GIT, $git, $version, 1, 0 )
      if defined $git;
    if ( defined $stable && defined $git ) {
        for my $section (
            [ '%post selinux',   '%posttrans selinux' ],
            [ '%postun selinux', '%files' ],
          )
        {
            my $stable_section =
              extract_between( $stable, $section->[0], $section->[1] );
            my $git_section =
              extract_between( $git, $section->[0], $section->[1] );
            if ( defined $stable_section && defined $git_section ) {
                add_error( $RPM_GIT,
"$section->[0] port-labeling scriptlet differs from $RPM_STABLE"
                ) unless $stable_section eq $git_section;
            }
        }
    }
    my $static = read_required($RPM_STATIC);
    validate_rpm_spec( $RPM_STATIC, $static, $version, 0, 1 )
      if defined $static;

    my $checksum_text = read_required($RPM_SOURCE_SHA);
    my $digest;
    my $archive_version = $version;
    my $archive_name    = qr/openi2pd-($numeric_version)-source[.]tar[.]gz/x;
    if ( defined $checksum_text ) {
        if ( $checksum_text =~ /\A([0-9a-f]{64})[ ]{2}$archive_name\n?\z/x ) {
            my ( $sha, $checksum_version ) = ( $1, $2 );
            $digest = $sha;

            # Only the exact published predecessor may lag the product.
            if (   $version eq '4.2.0'
                && $sha eq
'c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3'
              )
            {
                $archive_version = '4.1.0';
            }
            if (   $version eq '4.3.0'
                && $sha eq
'23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1'
              )
            {
                $archive_version = '4.2.0';
            }
            if (   $version eq '4.3.1'
                && $sha eq
'bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a'
              )
            {
                $archive_version = '4.3.0';
            }
            add_error( $RPM_SOURCE_SHA,
"source version $checksum_version does not match $archive_version"
            ) unless $checksum_version eq $archive_version;
        }
        else {
            add_error( $RPM_SOURCE_SHA,
'must contain one lowercase SHA-256 and openi2pd-X.Y.Z-source.tar.gz'
            );
        }
    }
    return ( $digest, $archive_version );
}

sub validate_formula_archive {
    my ( $formula, $version, $digest ) = @_;
    my $url_count = () = $formula =~ /^\s*url\s+"([^"]+)"\s*$/mgx;
    my @urls      = $formula      =~ /^\s*url\s+"([^"]+)"\s*$/mgx;
    add_error( $FORMULA, 'missing or duplicate url assignment' )
      unless $url_count == 1;
    my $expected_url =
        'https://github.com/daviduhden/openi2pd/releases/download/'
      . "v$version/openi2pd-$version-source.tar.gz";
    if ( $url_count == 1 ) {
        add_error( $FORMULA, "url is $urls[0], expected $expected_url" )
          unless $urls[0] eq $expected_url;
    }
    my @sha = $formula =~ /^\s*sha256\s+"([0-9a-fA-F]{64})"\s*$/mgx;
    add_error( $FORMULA, 'missing or duplicate sha256 assignment' )
      unless @sha == 1;
    if ( @sha == 1 && defined $digest ) {
        add_error( $FORMULA,
            "sha256 $sha[0] differs from $RPM_SOURCE_SHA $digest" )
          unless lc( $sha[0] ) eq $digest;
    }
    my @formula_version = $formula =~ /^\s*version\s+"([^"]+)"\s*$/mgx;
    add_error( $FORMULA, 'duplicate version assignment' )
      if @formula_version > 1;
    if ( @formula_version == 1 ) {
        add_error( $FORMULA,
            "version is $formula_version[0], expected $version" )
          unless $formula_version[0] eq $version;
    }
    return;
}

sub validate_homebrew {
    my ( $version, $digest ) = @_;
    my $formula = read_required($FORMULA);
    return unless defined $formula;
    check_no_python_or_inline( $FORMULA, $formula, 'ruby' );
    add_error( $FORMULA, 'missing class Openi2pd < Formula' )
      unless $formula =~ /^\s*class\s+Openi2pd\s*<\s*Formula\s*$/mx;
    validate_formula_archive( $formula, $version, $digest );

    add_error( $FORMULA, 'license must be BSD-3-Clause' )
      unless $formula =~ /^\s*license\s+"BSD-3-Clause"\s*$/mx;
    for my $required (
        qw(cmake ninja boost miniupnpc ncurses openssl@4 perl zlib-ng-compat))
    {
        add_error( $FORMULA, "missing depends_on \"$required\"" )
          unless $formula =~
          /^\s*depends_on\s+"\Q$required\E"(?:\s*=>\s*:build)?\s*$/mx;
    }
    add_error( $FORMULA, 'must declare depends_on :linux' )
      unless $formula =~ /^\s*depends_on\s+:linux\s*$/mx;
    add_error( $FORMULA, 'must not use uses_from_macos' )
      if $formula =~ /^\s*uses_from_macos\b/mx;
    add_error( $FORMULA, 'must declare livecheck' )
      unless $formula =~ /^\s*livecheck\s+do\s*$/mx;
    add_error( $FORMULA, 'must deny network access' )
      unless $formula =~ /^\s*deny_network_access!\s*$/mx;
    add_error( $FORMULA, 'must use declarative post_install_steps' )
      unless $formula =~ /^\s*post_install_steps\s+do\s*$/mx;
    add_error( $FORMULA, 'must not define def post_install' )
      if $formula =~ /^\s*def\s+post_install\b/mx;
    add_error( $FORMULA, 'must provide brew services integration' )
      unless $formula =~ /^\s*service\s+do\s*$/mx;
    add_error( $FORMULA, 'service stop_timeout must be 660' )
      unless $formula =~ /^\s*stop_timeout\s+660\s*$/mx;
    add_error( $FORMULA, 'must provide test block' )
      unless $formula =~ /^\s*test\s+do\s*$/mx;
    add_error( $FORMULA, 'must conflict with upstream i2pd' )
      unless $formula =~ /^\s*conflicts_with\s+"i2pd"/mx;
    add_error( $FORMULA,
        'formula must install LICENSE, NOTICE, docs/LICENSE and tools/LICENSE' )
      unless $formula =~ /doc[.]install\s+"LICENSE"\s*,\s*"NOTICE"/x
      && $formula     =~ /"tools\/LICENSE"/x
      && $formula     =~ /"docs\/LICENSE"/x;
    return;
}

sub parse_bsd_makefile {
    my ( $relative, $text ) = @_;
    my @logical;
    my $buffer  = '';
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        my $continued = $line =~ s/\\\s*\z//x;
        $buffer .= $line;
        if ($continued) {
            $buffer .= ' ';
        }
        else {
            push @logical, { line => $line_no, text => $buffer };
            $buffer = '';
        }
    }
    push @logical, { line => $line_no, text => $buffer }
      if length $buffer;
    my %simple;
    my %append;
    my $current_target;
    my %target_commands;
    for my $item_row (@logical) {
        my $line = $item_row->{text};
        if ( $line =~ /\A([A-Za-z_][A-Za-z0-9_]*)\s*\+=\s*(.*)\z/x ) {
            push @{ $append{$1} }, $2;
            next;
        }
        if ( $line =~ /\A([A-Za-z_][A-Za-z0-9_]*)\s*[?:]?=\s*(.*)\z/x ) {
            $simple{$1} = $2;
            next;
        }
        if ( $line =~ /\A([^\s\#][^:]*):(?:\s*(.*))?\z/x ) {
            $current_target = $1;
            push @{ $target_commands{$current_target} }, $2
              if defined $2 && $2 =~ /\S/x;
            next;
        }
        if ( $line =~ /\A\t(.*)\z/x && defined $current_target ) {
            push @{ $target_commands{$current_target} }, $1;
            next;
        }
    }
    return {
        simple          => \%simple,
        append          => \%append,
        target_commands => \%target_commands,
    };
}

sub validate_openbsd_libraries {
    my ( $simple, $parsed ) = @_;
    my $wantlib = join ' ',
      ( $simple->{WANTLIB} // '' ),
      @{ $parsed->{append}{WANTLIB} // [] };
    for my $library (
        qw(
        boost_container-mt boost_json-mt boost_program_options-mt
        boost_url-mt crypto m miniupnpc ncursesw ssl util z
        )
      )
    {
        add_error( $OPENBSD_MAKEFILE, "WANTLIB missing $library" )
          unless $wantlib =~ /(?<![A-Za-z0-9_-])\Q$library\E(?![A-Za-z0-9_-])/x;
    }
    for my $removed (qw(boost_atomic-mt boost_filesystem-mt)) {
        add_error( $OPENBSD_MAKEFILE, "WANTLIB must not list removed $removed" )
          if $wantlib =~ /(?<![A-Za-z0-9_-])\Q$removed\E(?![A-Za-z0-9_-])/x;
    }
    return;
}

sub validate_openbsd_makefile {
    my ($version) = @_;
    my $makefile = read_required($OPENBSD_MAKEFILE);
    if ( defined $makefile ) {
        check_no_python_or_inline( $OPENBSD_MAKEFILE, $makefile, 'makefile' );
        my $parsed = parse_bsd_makefile( $OPENBSD_MAKEFILE, $makefile );
        my $simple = $parsed->{simple};
        for my $assignment (
            [ 'GH_ACCOUNT',      'daviduhden' ],
            [ 'GH_PROJECT',      'openi2pd' ],
            [ 'GH_TAGNAME',      "v$version" ],
            [ 'CONFIGURE_STYLE', 'cmake' ],
            [ 'NO_TEST',         'Yes' ],
            [ 'SEPARATE_BUILD',  'Yes' ],
            [ 'WRKSRC',          '${WRKDIST}/build' ],
            [ 'WRKBUILD',        '${WRKDIST}/obj' ],
          )
        {
            add_error( $OPENBSD_MAKEFILE,
                "assignment $assignment->[0] must be $assignment->[1]" )
              unless defined $simple->{ $assignment->[0] }
              && $simple->{ $assignment->[0] } eq $assignment->[1];
        }
        add_error( $OPENBSD_MAKEFILE, 'DISTNAME must derive from GH_TAGNAME' )
          unless ( $simple->{DISTNAME} // '' ) =~
          /\Aopeni2pd-\$\{GH_TAGNAME:S\/\^v\/\/\}\z/x;
        add_error( $OPENBSD_MAKEFILE, 'PKGNAME must derive from GH_TAGNAME' )
          unless ( $simple->{PKGNAME} // '' ) =~
          /\Ai2pd-\$\{GH_TAGNAME:S\/\^v\/\/\}\z/x;
        my $configure_args = join "\n",
          ( $simple->{CONFIGURE_ARGS} // '' ),
          @{ $parsed->{append}{CONFIGURE_ARGS} // [] };
        for my $flag (
            qw(
            I2PD_BUILD_TUI=ON
            I2PD_BUILD_TOOLS=OFF
            I2PD_TUI_REQUIRED=ON
            WITH_LIBRARY=OFF
            WITH_HARDENING=ON
            BUILD_TESTING=OFF
            I2PD_INSTALL_DOCS=OFF
            I2PD_INSTALL_CONFIG=OFF
            I2PD_SERVICE_MANAGER=none
            I2PD_OPENSSL_EXPECT=LibreSSL
            )
          )
        {
            add_error( $OPENBSD_MAKEFILE, "CONFIGURE_ARGS missing -D$flag" )
              unless $configure_args =~ /-D\Q$flag\E(?:\s|\\|\z)/x;
        }
        validate_openbsd_libraries( $simple, $parsed );

        my $install_commands = join "\n",
          @{ $parsed->{target_commands}{'post-install'} // [] };
        for my $phase (qw(dirs data script)) {
            add_error( $OPENBSD_MAKEFILE,
"post-install must invoke install-examples.sh $phase through \${.CURDIR}"
              )
              unless $install_commands =~
              /sh\s+"\$\{\.CURDIR\}\/install-examples\.sh"\s+\Q$phase\E\b/x;
        }
        add_error( $OPENBSD_MAKEFILE,
            'post-install must not reference the older WRKDIST helper path' )
          if $makefile =~
          /\$\{WRKDIST\}\/contrib\/openbsd\/port\/install-examples[.]sh/x;
    }
    return;
}

sub validate_openbsd_samples {
    my ( $plist, $plist_lines, $installer ) = @_;
    my $sample_count = 0;
    for my $line ( @{$plist_lines} ) {
        next unless $line =~ /\A\@sample\s+(.+?)\s*\z/x;
        ++$sample_count;
        my $target           = $1;
        my $directory_sample = ( $target =~ m{/\z}x ) ? 1 : 0;
        $target =~ s/\$\{LOCALSTATEDIR\}/var/gx;
        $target =~ s/\$\{SYSCONFDIR\}/etc/gx;
        $target =~ s/\$\{TRUEPREFIX\}/local/gx;
        $target =~ s{/+\z}{}gx;
        my $mirror       = "share/examples/$target";
        my $mirror_found = grep {
            $directory_sample
              ? /\A\Q$mirror\E(?:\/|\s*\z)/x
              : /\A\Q$mirror\E\s*\z/x
        } @{$plist_lines};
        add_error( $OPENBSD_PLIST, "missing \@sample mirror $mirror" )
          unless $mirror_found;
        if ( defined $installer ) {
            add_error( $OPENBSD_INSTALLER,
                "missing mirror installation $mirror" )
              if index( $installer, $mirror ) < 0;
        }
    }
    add_error( $OPENBSD_PLIST, 'expected at least five @sample entries' )
      if $sample_count < 5;
    add_error( $OPENBSD_PLIST,
        'must not sample a package-owned certificate directory' )
      if $plist =~ /^\@sample\s+\$\{LOCALSTATEDIR\}\/i2pd\/certificates\//mx;
    return;
}

sub validate_openbsd_plist {
    my ($plist_lines) = @_;
    my $has_group =
      grep { /\A\@newgroup\s+_i2pd:838\s*\z/x } @{$plist_lines};
    my $account = '_i2pd:838:838:i2pd:0:0:i2pd account:/var/i2pd:/sbin/nologin';
    my $has_user = grep { /\A\@newuser\s+\Q$account\E\s*\z/x } @{$plist_lines};
    add_error( $OPENBSD_PLIST, 'missing @newgroup _i2pd:838' )
      unless $has_group;
    add_error( $OPENBSD_PLIST, 'missing @newuser with i2pd login class' )
      unless $has_user;
    add_error( $OPENBSD_PLIST, 'missing @rcscript registration' )
      unless grep { /\A\@rcscript\s+\$\{RCDIR\}\/i2pd\s*\z/x } @{$plist_lines};
    add_error( $OPENBSD_PLIST, 'missing @mode 0700' )
      unless grep { /\A\@mode\s+0700\s*\z/x } @{$plist_lines};

    for my $required (
        qw(
        share/doc/i2pd/LICENSE
        share/doc/i2pd/NOTICE
        share/doc/i2pd/LICENSE.i2pd-tools
        share/applications/openi2pd.desktop
        share/metainfo/openi2pd.metainfo.xml
        share/icons/hicolor/scalable/apps/openi2pd.svg
        share/icons/hicolor/256x256/apps/openi2pd.png
        man/man1/i2pd.1
        man/man1/i2pd-tui.1
        share/examples/var/i2pd/README
        share/examples/var/i2pd/subscriptions.txt
        share/examples/etc/i2pd/i2pd.conf
        share/examples/etc/login.conf.d/i2pd
        )
      )
    {
        add_error( $OPENBSD_PLIST, "missing required payload entry $required" )
          unless grep { /\A\Q$required\E\s*\z/x } @{$plist_lines};
    }
    add_error( $OPENBSD_PLIST,
        'certificates must not be @sample state entries' )
      if grep { /\A\@sample\s+\$\{LOCALSTATEDIR\}\/i2pd\/certificates\//x }
      @{$plist_lines};
    return;
}

sub validate_openbsd {
    my ($version) = @_;
    validate_openbsd_makefile($version);

    my $plist     = read_required($OPENBSD_PLIST);
    my $installer = read_required($OPENBSD_INSTALLER);
    my $plist_lines;
    if ( defined $plist ) {
        $plist_lines = [ split /\n/x, $plist, -1 ];
        validate_openbsd_plist($plist_lines);
        validate_openbsd_samples( $plist, $plist_lines, $installer );

    }
    if ( defined $installer ) {
        check_no_python_or_inline( $OPENBSD_INSTALLER, $installer, 'shell' );
        for my $required (
            qw(
            share/examples/etc/i2pd
            share/examples/var/i2pd
            share/examples/var/i2pd/subscriptions.txt
            share/doc/i2pd/NOTICE
            share/doc/i2pd/LICENSE
            share/doc/i2pd/LICENSE.i2pd-tools
            )
          )
        {
            add_error( $OPENBSD_INSTALLER,
                "missing required installation path $required" )
              if index( $installer, $required ) < 0;
        }
    }
    for my $sample_file (
        qw(
        contrib/openbsd/i2pd.conf contrib/tunnels.conf
        contrib/tunnels.d/README contrib/openbsd/i2pd.login
        contrib/openbsd/port/pkg/var-i2pd.README
        LICENSE NOTICE tools/LICENSE
        )
      )
    {
        entry_exists( $sample_file, 'file' );
    }
    my $descr = read_required('contrib/openbsd/port/pkg/DESCR');
    if ( defined $descr ) {
        add_error( 'contrib/openbsd/port/pkg/DESCR',
            'pkg/DESCR must describe the C++ implementation' )
          unless $descr =~ /C\+\+\s+implementation/x;
        add_error( 'contrib/openbsd/port/pkg/DESCR',
            'pkg/DESCR must not claim native tools the port omits' )
          if $descr =~ /\bnative\s+tools\b/x;
    }
    return;
}

sub validate_apparmor_modes {
    my ( $relative, $line, $line_no ) = @_;
    if ( $line =~ /\bcomplain\b/ix ) {
        add_error( $relative, "line $line_no: complain mode is forbidden" );
    }
    if ( $line =~ /\bunconfined\b/ix ) {
        add_error( $relative,
            "line $line_no: unconfined profile/rule is forbidden" );
    }
    if ( $line =~ /\b(?:permissive|unconfined_domain|dontaudit)\b/ix ) {
        add_error( $relative,
"line $line_no: permissive, unconfined_domain or dontaudit rule is forbidden"
        );
    }
    return;
}

sub validate_apparmor_scope {
    my ( $relative, $line, $line_no ) = @_;
    my $scope = $line;
    $scope =~ s/\A\s*(?:owner\s+|deny\s+|allow\s+)?//x;
    if ( $scope =~ m{\A/(?:\*|\s|,)}x || $scope =~ /\A\*+\s/x ) {
        unless ( $scope =~ m{\A/\s+r,\s*\z}x ) {
            add_error( $relative,
                "line $line_no: global filesystem rule is forbidden" );
        }
    }
    if (   $line =~ /\A\s*capability\s*,\s*\z/x
        || $line =~ /\A\s*(?:allow\s+)?all\s*,/x )
    {
        add_error( $relative,
            "line $line_no: global capability rule is forbidden" );
    }
    return;
}

sub validate_apparmor_rules {
    my ( $relative, $text ) = @_;
    if ( $relative eq 'contrib/apparmor/usr.bin.i2pd' ) {
        for my $required_regex (
            [ qr/^\s*\/\s+r\s*,\s*$/mx,           '/ r' ],
            [ qr/^\s*\/var\/\s+r\s*,\s*$/mx,      '/var/ r' ],
            [ qr/^\s*\/var\/lib\/\s+r\s*,\s*$/mx, '/var/lib/ r' ],
            [ qr/^\s*\/var\/log\/\s+r\s*,\s*$/mx, '/var/log/ r' ],
            [
                qr/^\s*\/var\/lib\/i2pd\/\s+rwk\s*,\s*$/mx,
                '/var/lib/i2pd/ rwk'
            ],
            [
                qr/^\s*\/var\/lib\/i2pd\/\*\*\s+rwk\s*,\s*$/mx,
                '/var/lib/i2pd/** rwk'
            ],
            [
                qr/^\s*\/var\/log\/i2pd\/\*\*\s+rw\s*,\s*$/mx,
                '/var/log/i2pd/** rw'
            ],
            [
                qr/^\s*\/\{var\/,\}run\/i2pd\/\*\.sock\s+rw\s*,\s*$/mx,
                '/{var/,}run/i2pd/*.sock rw'
            ],
            [
                qr/^\s*\/\{usr\/,\}bin\/i2pd\s+mixr\s*,\s*$/mx,
                '/{usr/,}bin/i2pd mixr'
            ],
            [ qr/^\s*\/etc\/i2pd\/\*\*\s+r\s*,\s*$/mx, '/etc/i2pd/** r' ],
            [
                qr/^\s*\@\{system_share_dirs\}\/i2pd\/\*\*\s+r\s*,\s*$/mx,
                '@{system_share_dirs}/i2pd/** r'
            ],
            [
                qr/^\s*\#include\s+<abstractions\/ssl_certs>\s*$/mx,
                '#include <abstractions/ssl_certs>'
            ],
          )
        {
            add_error( $relative,
                "router profile missing required rule $required_regex->[1]" )
              unless $text =~ $required_regex->[0];
        }
        add_error( $relative,
            'router profile must not use mr instead of mixr for i2pd' )
          if $text =~ /^\s*\/\{usr\/,\}bin\/i2pd\s+mr\s*,\s*$/mx;
    }
    elsif ( $relative eq 'contrib/apparmor/usr.bin.i2pd-tui' ) {
        my $tui_owner_prefix = qr/^\s*owner\s+\@\{HOME\}\/\.openi2pd-tui\./mx;
        my $tui_owner_suffix = qr/\{conf,keys,tmp\}\s+rw\s*,\s*$/mx;
        for my $required_regex (
            [ qr/^\s*\/etc\/i2pd\/\s+r\s*,\s*$/mx,     '/etc/i2pd/ r' ],
            [ qr/^\s*\/etc\/i2pd\/\*\*\s+r\s*,\s*$/mx, '/etc/i2pd/** r' ],
            [
                qr/^\s*\/var\/lib\/i2pd\/i2pd-tui\.sock\s+rw\s*,\s*$/mx,
                '/var/lib/i2pd/i2pd-tui.sock rw'
            ],
            [
                qr/^\s*owner\s+\@\{HOME\}\/\.i2pd\/i2pd\.conf\s+r\s*,\s*$/mx,
                'owner @{HOME}/.i2pd/i2pd.conf r'
            ],
            [
qr/^\s*owner\s+\@\{HOME\}\/\.i2pd\/i2pd-tui\.sock\s+rw\s*,\s*$/mx,
                'owner @{HOME}/.i2pd/i2pd-tui.sock rw'
            ],
            [ qr/^\s*owner\s+\@\{HOME\}\/\s+r\s*,\s*$/mx, 'owner @{HOME}/ r' ],
            [
                qr/$tui_owner_prefix $tui_owner_suffix/mx,
                'owner @{HOME}/.openi2pd-tui.{conf,keys,tmp} rw'
            ],
            [ qr/^\s*\/dev\/tty\s+rw\s*,\s*$/mx, '/dev/tty rw' ],
          )
        {
            add_error( $relative,
                "TUI profile missing required rule $required_regex->[1]" )
              unless $text =~ $required_regex->[0];
        }
        add_error( $relative,
            'TUI profile must not grant router state or nameservice access' )
          if $text =~ /^\s*\/var\/lib\/i2pd\/\*\*\s/mx
          || $text =~ /abstractions\/nameservice/x;
        add_error( $relative, 'TUI profile must restrict home file access' )
          if $text =~ qr{^\s*(?:owner\s+)?\@\{HOME\}/[^\s]*\*}mx;
    }
    elsif ( $relative eq 'contrib/apparmor/docker-i2pd' ) {
        for my $required_regex (
            [ qr/^\s*\/\s+r\s*,\s*$/mx,             '/ r' ],
            [ qr/^\s*\/home\/\s+r\s*,\s*$/mx,       '/home/ r' ],
            [ qr/^\s*\/home\/i2pd\/\s+r\s*,\s*$/mx, '/home/i2pd/ r' ],
            [
                qr/^\s*\/home\/i2pd\/data\/\s+rw\s*,\s*$/mx,
                '/home/i2pd/data/ rw'
            ],
            [
                qr/^\s*\#include\s+<abstractions\/ssl_certs>\s*$/mx,
                '#include <abstractions/ssl_certs>'
            ],
            [
                qr/^\s*deny\s+\/home\/i2pd\/data\/i2pd\.conf\s+w\s*,\s*$/mx,
                'deny /home/i2pd/data/i2pd.conf w'
            ],
          )
        {
            add_error( $relative,
                "container profile missing required rule $required_regex->[1]" )
              unless $text =~ $required_regex->[0];
        }
    }
    return;
}

sub validate_apparmor_structure {
    my ( $relative, $text ) = @_;
    my @lines                = split /\n/x, $text, -1;
    my $basename             = basename($relative);
    my $has_tunables         = 0;
    my $has_local_include    = 0;
    my $profile_declarations = 0;
    my $brace_depth          = 0;
    for my $line_index ( 0 .. $#lines ) {
        my $line    = $lines[$line_index];
        my $line_no = $line_index + 1;
        if ( $line =~ /\A\s*\#include\s+<tunables\/global>/x ) {
            ++$has_tunables;
            next;
        }
        if ( $line =~ /\A\s*\#include\s+if\s+exists\s+<local\/([^>]+)>\s*\z/x )
        {
            $has_local_include = 1 if $1 eq $basename;
            next;
        }
        if ( $line =~ /\A\s*\#include\s+<local\/([^>]+)>\s*\z/x ) {
            add_error( $relative,
                "line $line_no: local include must use 'if exists'" );
            next;
        }
        next if $line =~ /\A\s*\#/x || $line !~ /\S/x;
        validate_apparmor_modes( $relative, $line, $line_no );

        my $declaration = qr/\A\s*(?:profile\s+)?([A-Za-z0-9_.-]+)/x;
        if ( $line =~ /$declaration(?:\s+\S+)?\s+flags=\(([^)]*)\)\s*\{\s*\z/x )
        {
            my ( $name, $flags ) = ( $1, $2 );
            ++$profile_declarations;
            add_error( $relative,
                "profile $name must include attach_disconnected" )
              unless $flags =~ /\battach_disconnected\b/x;
            ++$brace_depth;
            next;
        }
        if ( $line =~ /\A\s*profile\s+([A-Za-z0-9_.-]+)/x ) {
            my $name = $1;
            ++$profile_declarations;
            add_error( $relative,
                "profile $name must declare flags=(...attach_disconnected...)" )
              unless $line =~ /flags=\([^)]*\battach_disconnected\b/x;
            next;
        }
        validate_apparmor_scope( $relative, $line, $line_no );

        $brace_depth++ if $line =~ /\{\s*\z/x;
        $brace_depth-- if $line =~ /\A\s*\}/x;
    }
    add_error( $relative, 'missing #include <tunables/global>' )
      unless $has_tunables;
    add_error( $relative, "missing #include if exists <local/$basename>" )
      unless $has_local_include;
    add_error( $relative,
        'missing profile declaration with flags=(attach_disconnected)' )
      unless $profile_declarations;
    add_error( $relative, 'profile braces are unbalanced' )
      if $brace_depth != 0;
    return;
}

sub validate_apparmor_profiles {
    my @profiles;
    list_files_recursive( 'contrib/apparmor', undef, \@profiles );
    @profiles = sort @profiles;
    if ( !@profiles ) {
        add_error( 'contrib/apparmor', 'missing AppArmor profile files' );
    }
    for my $required (
        'contrib/apparmor/usr.bin.i2pd',
        'contrib/apparmor/usr.bin.i2pd-tui',
        'contrib/apparmor/docker-i2pd'
      )
    {
        add_error( $required, 'missing required AppArmor profile' )
          unless path_exists($required);
    }
    for my $relative (@profiles) {
        next if basename($relative) =~ /\.(?:md|txt)\z/ix;
        my $text = read_required($relative);
        next unless defined $text;
        validate_apparmor_structure( $relative, $text );
        validate_apparmor_rules( $relative, $text );

    }
    return;
}

sub shell_strip_comment_local {
    my ($line) = @_;
    return strip_hash_comment($line);
}

sub shell_brace_delta {
    my ($line) = @_;
    my $clean  = strip_hash_comment($line);
    my $quote  = '';
    my $delta  = 0;
    my $length = length $clean;
    for ( my $index = 0 ; $index < $length ; ++$index ) {
        my $char = substr( $clean, $index, 1 );
        if ( length $quote ) {
            if ( $quote eq '"' && $char eq '\\' ) {
                ++$index;
                next;
            }
            if ( $char eq $quote ) {
                $quote = '';
            }
            next;
        }
        if ( $char eq '\\' ) {
            ++$index;
            next;
        }
        if ( $char eq "'" || $char eq '"' ) {
            $quote = $char;
            next;
        }
        ++$delta if $char eq '{';
        --$delta if $char eq '}';
    }
    return $delta;
}

sub token_quote_character {
    my ($raw) = @_;
    return ''
      unless defined $raw && $raw =~ /\A(['"])(.*)\1\z/sx;
    my ( $quote, $body ) = ( $1, $2 );
    return ''
      if $body =~ /(?<!\\)\Q$quote\E/x;
    return $quote;
}

sub parse_shell_word_at {
    my ( $string, $position ) = @_;
    my $length = length $string;
    my $start  = $position;
    while ( $start < $length
        && substr( $string, $start, 1 ) =~ /[ \t\r\n]/x )
    {
        ++$start;
    }
    my $index   = $start;
    my $value   = '';
    my $quote   = '';
    my $started = 0;
    while ( $index < $length ) {
        my $char = substr( $string, $index, 1 );
        if ( length $quote ) {
            if ( $quote eq '"' && $char eq '\\' && $index + 1 < $length ) {
                my $next = substr( $string, $index + 1, 1 );
                $value .= $next if $next ne "\n";
                $index += 2;
                next;
            }
            if ( $char eq $quote ) {
                $quote = '';
                ++$index;
                next;
            }
            $value .= $char;
            ++$index;
            next;
        }
        if ( $char eq "'" || $char eq '"' ) {
            $quote   = $char;
            $started = 1;
            ++$index;
            next;
        }
        if ( $char eq '\\' && $index + 1 < $length ) {
            my $next = substr( $string, $index + 1, 1 );
            $value .= $next if $next ne "\n";
            $index += 2;
            $started = 1;
            next;
        }
        if ( $char =~ /[ \t\r\n]/x ) {
            last;
        }
        if ( $char eq '#' && !$started ) {
            last;
        }
        $value .= $char;
        $started = 1;
        ++$index;
    }
    my $raw = substr( $string, $start, $index - $start );
    return {
        value     => $value,
        raw       => $raw,
        raw_start => $start,
        raw_end   => $index,
        quote     => token_quote_character($raw),
        started   => $started,
    };
}

sub parse_shell_array_token {
    my ( $inner, $index, $length ) = @_;
    my $value   = '';
    my $quote   = '';
    my $started = 0;
    while ( $index < $length ) {
        my $char = substr( $inner, $index, 1 );
        if ( length $quote ) {
            if (   $quote eq '"'
                && $char eq '\\'
                && $index + 1 < $length )
            {
                my $next = substr( $inner, $index + 1, 1 );
                $value .= $next if $next ne "\n";
                $index += 2;
                next;
            }
            if ( $char eq $quote ) {
                $quote = '';
                ++$index;
                next;
            }
            $value .= $char;
            ++$index;
            next;
        }
        if ( $char eq "'" || $char eq '"' ) {
            $quote   = $char;
            $started = 1;
            ++$index;
            next;
        }
        if ( $char eq '\\' && $index + 1 < $length ) {
            my $next = substr( $inner, $index + 1, 1 );
            $value .= $next if $next ne "\n";
            $index += 2;
            $started = 1;
            next;
        }
        if ( $char =~ /[ \t\r\n]/x ) {
            last;
        }
        if ( $char eq '#' && !$started ) {
            last;
        }
        $value .= $char;
        $started = 1;
        ++$index;
    }
    return ( $value, $index );
}

sub parse_shell_array_inner {
    my ( $inner, $base_offset ) = @_;
    my @elements;
    my $length = length $inner;
    my $index  = 0;
    while ( $index < $length ) {
        while ( $index < $length
            && substr( $inner, $index, 1 ) =~ /[ \t\r\n]/x )
        {
            ++$index;
        }
        last if $index >= $length;
        if ( substr( $inner, $index, 1 ) eq '#' ) {
            my $newline = index( $inner, "\n", $index );
            $index = $newline < 0 ? $length : $newline + 1;
            next;
        }
        my $start = $index;
        my $value;
        ( $value, $index ) = parse_shell_array_token( $inner, $index, $length );

        my $raw = substr( $inner, $start, $index - $start );
        push @elements,
          {
            value     => $value,
            raw       => $raw,
            raw_start => $base_offset + $start,
            raw_end   => $base_offset + $index,
            quote     => token_quote_character($raw),
          };
    }
    return \@elements;
}

sub find_array_close {
    my ( $text, $open_index ) = @_;
    my $length = length $text;
    my $depth  = 0;
    my $quote  = '';
    my $index  = $open_index;
    while ( $index < $length ) {
        my $char = substr( $text, $index, 1 );
        if ( length $quote ) {
            if ( $quote eq '"' && $char eq '\\' && $index + 1 < $length ) {
                $index += 2;
                next;
            }
            if ( $char eq $quote ) {
                $quote = '';
            }
            ++$index;
            next;
        }
        if ( $char eq '\\' && $index + 1 < $length ) {
            $index += 2;
            next;
        }
        if ( $char eq "'" || $char eq '"' ) {
            $quote = $char;
            ++$index;
            next;
        }
        if (
            $char eq '#'
            && ( $index == $open_index
                || substr( $text, $index - 1, 1 ) =~ /\s/x )
          )
        {
            my $newline = index( $text, "\n", $index );
            $index = $newline < 0 ? $length : $newline + 1;
            next;
        }
        if ( $char eq '(' ) {
            ++$depth;
        }
        elsif ( $char eq ')' ) {
            --$depth;
            return $index if $depth == 0;
        }
        ++$index;
    }
    return;
}

sub scan_pkgbuild {
    my ( $relative, $text ) = @_;
    my @line_starts;
    my @line_texts;
    my $length   = length $text;
    my $position = 0;
    while ( $position < $length ) {
        my $newline = index( $text, "\n", $position );
        my $end     = $newline < 0 ? $length : $newline;
        push @line_texts,  substr( $text, $position, $end - $position );
        push @line_starts, $position;
        $position = $newline < 0 ? $length : $newline + 1;
    }
    if ( !@line_texts ) {
        push @line_texts,  '';
        push @line_starts, 0;
    }
    my @assignments;
    my %functions;
    my $line_count      = scalar @line_texts;
    my $line_index      = 0;
    my $function_header = qr/\A\s*(?:function\s+)?([A-Za-z_][A-Za-z0-9_-]*)/x;
    while ( $line_index < $line_count ) {
        my $line       = $line_texts[$line_index];
        my $line_start = $line_starts[$line_index];
        my $clean      = strip_hash_comment($line);
        if (
            $clean =~ /$function_header
                \s*\(\s*\)\s*\{/x
          )
        {
            my $name      = $1;
            my $depth     = shell_brace_delta($line);
            my $body      = $line;
            my $next_line = $line_index + 1;
            while ( $depth > 0 && $next_line < $line_count ) {
                $depth += shell_brace_delta( $line_texts[$next_line] );
                $body .= "\n" . $line_texts[$next_line];
                ++$next_line;
            }
            $functions{$name} = $body;
            $line_index = $next_line;
            next;
        }
        if (
            $clean =~ /$function_header
                \s*\(\s*\)\s*\z/x
          )
        {
            my $name      = $1;
            my $next_line = $line_index + 1;
            while ($next_line < $line_count
                && $line_texts[$next_line] =~ /\A\s*\z/x )
            {
                ++$next_line;
            }
            if ( $next_line < $line_count
                && strip_hash_comment( $line_texts[$next_line] ) =~ /\A\s*\{/x )
            {
                my $depth  = shell_brace_delta( $line_texts[$next_line] );
                my $body   = $line . "\n" . $line_texts[$next_line];
                my $cursor = $next_line + 1;
                while ( $depth > 0 && $cursor < $line_count ) {
                    $depth += shell_brace_delta( $line_texts[$cursor] );
                    $body .= "\n" . $line_texts[$cursor];
                    ++$cursor;
                }
                $functions{$name} = $body;
                $line_index = $cursor;
                next;
            }
        }
        if ( $clean =~ /\A\s*([A-Za-z_][A-Za-z0-9_]*)=(.*)\z/sx ) {
            my $name         = $1;
            my $equals       = index( $line, '=' );
            my $after_equals = $line_start + $equals + 1;
            my $tail         = substr( $text, $after_equals );
            if ( $tail =~ /\A[ \t]*(?:\r?\n[ \t]*)?\(/x ) {
                my $open      = index( $text, '(', $after_equals );
                my $array_end = find_array_close( $text, $open );
                if ( !defined $array_end ) {
                    add_error( $relative,
                            'line '
                          . ( $line_index + 1 )
                          . ": unterminated array assignment to $name" );
                    $line_index = $line_count;
                    next;
                }
                my $inner_start = $open + 1;
                my $inner =
                  substr( $text, $inner_start, $array_end - $inner_start );
                my $elements = parse_shell_array_inner( $inner, $inner_start );
                push @assignments,
                  {
                    name     => $name,
                    kind     => 'array',
                    line     => $line_index + 1,
                    elements => $elements,
                  };
                my $consumed =
                  substr( $text, $line_start, $array_end + 1 - $line_start );
                my $newlines = () = $consumed =~ /\n/gx;
                $line_index = $line_index + $newlines + 1;
                next;
            }
            my $word = parse_shell_word_at( $text, $after_equals );
            my $consumed =
              substr( $text, $line_start, $word->{raw_end} - $line_start );
            my $newlines = () = $consumed =~ /\n/gx;
            push @assignments,
              {
                name  => $name,
                kind  => 'scalar',
                line  => $line_index + 1,
                value => $word->{value},
                raw   => $word->{raw},
                quote => $word->{quote},
              };
            $line_index = $line_index + $newlines + 1;
            next;
        }
        ++$line_index;
    }
    return {
        assignments => \@assignments,
        functions   => \%functions,
    };
}

sub pkgbuild_scalar {
    my ( $relative, $scan, $name, $required ) = @_;
    my @matches = grep { $_->{name} eq $name } @{ $scan->{assignments} };
    if ( @matches > 1 ) {
        add_error( $relative, "duplicate $name assignment" );
        return;
    }
    if ( @matches == 0 ) {
        add_error( $relative, "missing $name assignment" ) if $required;
        return;
    }
    add_error( $relative, "$name must be a scalar assignment" )
      unless $matches[0]->{kind} eq 'scalar';
    return $matches[0]->{value};
}

sub pkgbuild_array {
    my ( $relative, $scan, $name, $required ) = @_;
    my @matches = grep { $_->{name} eq $name } @{ $scan->{assignments} };
    if ( @matches > 1 ) {
        add_error( $relative, "duplicate $name assignment" );
        return;
    }
    if ( @matches == 0 ) {
        add_error( $relative, "missing $name assignment" ) if $required;
        return;
    }
    my $entry = $matches[0];
    if ( $entry->{kind} eq 'array' ) {
        return [ map { $_->{value} } @{ $entry->{elements} } ];
    }
    add_error( $relative, "$name must be an array assignment" );
    return;
}

sub expand_shell_value {
    my ( $value, $variables ) = @_;
    return '' unless defined $value;
    for ( 1 .. 8 ) {
        my $changed = 0;
        $value =~ s{
            \$\{([A-Za-z_][A-Za-z0-9_]*)\}
        }{
            exists $variables->{$1}
              ? do { $changed = 1; $variables->{$1} }
              : "\${$1}"
        }gex;
        $value =~ s{
            \$([A-Za-z_][A-Za-z0-9_]*)
        }{
            exists $variables->{$1}
              ? do { $changed = 1; $variables->{$1} }
              : "\$$1"
        }gex;
        last unless $changed;
    }
    return $value;
}

sub split_source_specification {
    my ($entry) = @_;
    my ( $name, $url );
    if ( $entry =~ /\A([^:]+)::(.+)\z/sx ) {
        ( $name, $url ) = ( $1, $2 );
    }
    else {
        $name = $entry;
        $name =~ s{[?#].*\z}{}x;
        $name =~ s{\A.*/}{}x;
        $url = $entry;
    }
    return ( $name, $url );
}

sub is_vcs_source {
    my ($url) = @_;
    return defined $url && $url =~ /\A(?:git|hg|svn|bzr)\+/x ? 1 : 0;
}

sub is_release_source {
    my ( $name, $url ) = @_;
    return 0 unless defined $url;
    my $download = "$project_url/releases/download/";
    my $archive  = qr/openi2pd-$numeric_version-source[.]tar[.]gz/x;
    return 1
      if $url =~ m{\A\Q$download\E v$numeric_version/$archive\z}x;

    return 1
      if defined $name && $name =~ /\A$archive\z/x;
    return 0;
}

sub pkgbuild_version_fields {
    my ( $relative, $scan, $version ) = @_;
    my $pkgver = pkgbuild_scalar( $relative, $scan, 'pkgver', 1 );
    if ( defined $pkgver && $pkgver !~ $VERSION_PATTERN ) {
        add_error( $relative, "pkgver '$pkgver' is not X.Y.Z" );
    }
    elsif ( defined $pkgver && $pkgver ne $version ) {
        add_error( $relative, "pkgver is $pkgver, expected $version" );
    }
    my $pkgrel = pkgbuild_scalar( $relative, $scan, 'pkgrel', 1 );
    if ( defined $pkgrel && $pkgrel !~ $PKGREL_PATTERN ) {
        add_error( $relative,
            "pkgrel '$pkgrel' must be a positive integer or integer.integer" );
    }
    return ( $pkgver, $pkgrel );
}

sub pkgbuild_package_names {
    my ( $relative, $scan ) = @_;
    my @pkgname_matches =
      grep { $_->{name} eq 'pkgname' } @{ $scan->{assignments} };
    my @package_names;
    if ( @pkgname_matches > 1 ) {
        add_error( $relative, 'duplicate pkgname assignment' );
    }
    elsif ( @pkgname_matches == 0 ) {
        add_error( $relative, 'missing pkgname assignment' );
    }
    else {
        my $entry = $pkgname_matches[0];
        if ( $entry->{kind} eq 'array' ) {
            @package_names = map { $_->{value} } @{ $entry->{elements} };
        }
        else {
            @package_names = ( $entry->{value} );
        }
        add_error( $relative, 'pkgname is empty' ) unless @package_names;
        add_error( $relative, 'pkgname contains an empty value' )
          if grep { !length } @package_names;
    }
    return @package_names;
}

sub pkgbuild_source_records {
    my ( $relative, $checksum_values, @expanded ) = @_;
    my ( @records, @vcs_indices );
    my $release_index;
    for my $index ( 0 .. $#expanded ) {
        my $entry = $expanded[$index];
        my ( $name, $url ) = split_source_specification($entry);
        my $item_row = {
            index        => $index,
            name         => $name,
            url          => $url,
            expanded     => $entry,
            checksum     => $checksum_values->[$index],
            vcs          => is_vcs_source($url),
            release_like => is_release_source( $name, $url ),
        };
        push @records,     $item_row;
        push @vcs_indices, $index if $item_row->{vcs};
        if ( $item_row->{release_like} ) {
            if ( defined $release_index ) {
                add_error( $relative,
                    'source declares more than one release archive' );
            }
            else {
                $release_index = $index;
            }
        }
    }
    return ( \@records, \@vcs_indices, $release_index );
}

sub validate_vcs_recipe {
    my ( $relative, $vcs_indices, @records ) = @_;
    add_error( $relative, 'git recipe is missing a git+ VCS source' )
      unless @{$vcs_indices};
    my $fragment = qr/(?:\#[A-Za-z0-9._=\/-]+)?/x;
    for my $item_row (@records) {
        if ( $item_row->{vcs} ) {
            add_error( $relative,
                'VCS source must use the declared openi2pd git+ URL' )
              unless $item_row->{expanded} =~
              m{\A(?:[^: \t]+::)?git\+\Q$project_url\E(?:[.]git)?$fragment\z}x;
            add_error( $relative, 'VCS source checksum must be SKIP' )
              unless defined $item_row->{checksum}
              && uc( $item_row->{checksum} ) eq 'SKIP';
        }
        elsif ( $item_row->{release_like} ) {
            add_error( $relative,
                'git recipe must not use a release source archive' );
        }
        elsif ( defined $item_row->{checksum}
            && $item_row->{checksum} !~ /\ASKIP\z/x
            && $item_row->{checksum} !~ $SHA256_PATTERN )
        {
            add_error( $relative,
                "invalid sha256sums entry $item_row->{checksum}" );
        }
    }
    return;
}

sub validate_init_sources {
    my ( $relative, @records ) = @_;
    for my $item_row (@records) {
        next if $item_row->{vcs};
        my $checksum = $item_row->{checksum};
        add_error( $relative,
            'invalid sha256sums entry for ' . $item_row->{name} )
          if !defined $checksum
          || ( $checksum !~ /\ASKIP\z/x
            && $checksum !~ $SHA256_PATTERN );
    }
    return;
}

sub validate_release_archive {
    my ( $relative, $version, $digest, $release_index, $records ) = @_;
    my $expected_url =
        'https://github.com/daviduhden/openi2pd/releases/download/'
      . "v$version/openi2pd-$version-source.tar.gz";
    my $expected_name = "openi2pd-$version-source.tar.gz";
    if ( !defined $release_index ) {
        add_error( $relative, "missing release source $expected_name" );
    }
    else {
        my $item_row = $records->[$release_index];
        add_error( $relative,
            "source URL is $item_row->{url}, expected $expected_url" )
          unless $item_row->{url} eq $expected_url;
        add_error( $relative,
            "source name is $item_row->{name}, expected $expected_name" )
          unless $item_row->{name} eq $expected_name;
        my $checksum = $item_row->{checksum};
        add_error( $relative, 'stable release sha256sums must not be SKIP' )
          if !defined $checksum || $checksum =~ /\ASKIP\z/ix;
        add_error( $relative,
                "stable release sha256 is "
              . ( defined $checksum ? $checksum : '(missing)' )
              . ", expected $digest" )
          if defined $checksum
          && $checksum !~ /\ASKIP\z/ix
          && ( !defined $digest || lc($checksum) ne $digest );
    }
    return;
}

sub validate_other_sources {
    my ( $relative, $release_index, @records ) = @_;
    for my $item_row (@records) {
        next
          if defined $release_index
          && $item_row->{index} == $release_index;
        add_error( $relative, 'stable recipe must not use a VCS source' )
          if $item_row->{vcs};
        add_error( $relative,
            'stable recipe has unexpected remote source ' . $item_row->{url} )
          if defined $item_row->{url}
          && $item_row->{url} =~ m{\A(?:https?|ftp)://}x;
        add_error( $relative,
            'invalid sha256sums entry ' . $item_row->{checksum} )
          if defined $item_row->{checksum}
          && $item_row->{checksum} !~ /\ASKIP\z/x
          && $item_row->{checksum} !~ $SHA256_PATTERN;
    }
    return;
}

sub validate_pkgbuild_options {
    my ( $relative, $scan, $init_like, @package_names ) = @_;
    my $license_values = pkgbuild_array( $relative, $scan, 'license', 1 );
    if ( defined $license_values ) {
        add_error( $relative, 'license must include BSD-3-Clause' )
          unless grep { $_ eq 'BSD-3-Clause' } @{$license_values};
    }
    if ( !$init_like ) {
        my $options_values = pkgbuild_array( $relative, $scan, 'options', 0 );
        add_error( $relative,
            'options must disable the implicit debug package (!debug)' )
          unless defined $options_values
          && grep { $_ eq '!debug' } @{$options_values};
        for my $tui_package ( grep { /(?:^|-)tui\z/x } @package_names ) {
            my $function_name = "package_$tui_package";
            my $function      = $scan->{functions}{$function_name};
            if ( !defined $function ) {
                add_error( $relative,
"missing $function_name() function for TUI package $tui_package"
                );
                next;
            }
            my $body_text = $function;
            $body_text =~ s/\A[^\n]*\n//x;
            $body_text =~ s/\n}\s*\z/\n/x;
            my $body_scan = scan_pkgbuild( $relative, $body_text );
            my $depends_values =
              pkgbuild_array( $relative, $body_scan, 'depends', 0 );
            add_error( $relative,
                "$tui_package depends must include hicolor-icon-theme" )
              unless defined $depends_values
              && grep { $_ eq 'hicolor-icon-theme' } @{$depends_values};
        }
    }
    return;
}

sub validate_pkgbuild_payload {
    my ( $relative, $text, $scan, $init_like ) = @_;
    my @package_functions =
      grep { /\Apackage(?:_|$)/x } keys %{ $scan->{functions} };
    add_error( $relative, 'missing package() function' )
      unless @package_functions;
    my $package_body = join "\n",
      map { $scan->{functions}{$_} } @package_functions;
    if ( !$init_like ) {
        for my $license_file (qw(LICENSE NOTICE tools/LICENSE docs/LICENSE)) {
            add_error( $relative, "package() must install $license_file" )
              unless $package_body =~ /\Q$license_file\E/x
              || $text =~ /\Q$license_file\E/x;
        }
        add_error( $relative,
            'package() must install licenses under /usr/share/licenses' )
          unless $package_body =~
          /\/usr\/share\/licenses(?:\/\$\{?pkgname\}?)?/x;
    }
    else {
        add_error( $relative,
'init recipe package() must not install a systemd service or router binary'
          )
          if $relative =~ /-openrc|-runit|-s6|-dinit/x
          && $package_body =~ /contrib\/i2pd[.]service/x;
    }
    return;
}

sub srcinfo_path {
    my ($relative)         = @_;
    my $relative_directory = dirname($relative);
    my $pkgbuild_basename  = basename($relative);
    my $srcinfo_relative;
    if ( $pkgbuild_basename eq 'PKGBUILD' ) {
        $srcinfo_relative = "$relative_directory/.SRCINFO";
    }
    else {
        my $suffix = $pkgbuild_basename;
        $suffix =~ s/\APKGBUILD[.-]//x;
        my @candidates = (
            "$relative_directory/.SRCINFO",
            "$relative_directory/.SRCINFO.$suffix",
            "$relative_directory/.SRCINFO-$suffix",
        );
        for my $candidate (@candidates) {
            next unless path_exists($candidate);
            $srcinfo_relative = $candidate;
            last;
        }
        $srcinfo_relative = $candidates[1] unless defined $srcinfo_relative;
    }
    return $srcinfo_relative;
}

sub validate_pkgbuild_file {
    my ( $relative, $text, $version, $digest, $root_name ) = @_;
    check_no_python_or_inline( $relative, $text, 'recipe' );
    my $scan = scan_pkgbuild( $relative, $text );
    my ( $pkgver, $pkgrel ) =
      pkgbuild_version_fields( $relative, $scan, $version );

    my @package_names = pkgbuild_package_names( $relative, $scan );

    my $pkgbase = pkgbuild_scalar( $relative, $scan, 'pkgbase', 0 );
    $pkgbase = $package_names[0] if !defined $pkgbase && @package_names;
    my $identity =
      lc join( ' ', $relative, @package_names, ( $pkgbase // '' ) );
    my $init_like = $identity =~ $init_identity ? 1 : 0;

    my $git_like = $identity =~ /(?:^|[\/\s.-])git(?:$|[\/\s.-])/x ? 1 : 0;

    my $source_values   = pkgbuild_array( $relative, $scan, 'source', 1 ) // [];
    my $checksum_values = pkgbuild_array( $relative, $scan, 'sha256sums', 1 )
      // [];
    add_error( $relative,
        'source and sha256sums must have the same number of entries' )
      if @{$source_values} != @{$checksum_values};
    my %variables = (
        pkgver  => $pkgver           // $version,
        pkgrel  => $pkgrel           // '',
        pkgbase => $pkgbase          // '',
        pkgname => $package_names[0] // '',
    );
    my @expanded =
      map { expand_shell_value( $_, \%variables ) } @{$source_values};

    my ( $records, $vcs_indices, $release_index ) =
      pkgbuild_source_records( $relative, $checksum_values, @expanded );

    $git_like = 1 if @{$vcs_indices} && !defined $release_index;
    if ($git_like) {
        validate_vcs_recipe( $relative, $vcs_indices, @{$records} );
    }
    elsif ( $init_like && !defined $release_index ) {
        validate_init_sources( $relative, @{$records} );
    }
    else {
        validate_release_archive( $relative, $version, $digest, $release_index,
            $records );
        validate_other_sources( $relative, $release_index, @{$records} );

    }

    validate_pkgbuild_options( $relative, $scan, $init_like, @package_names );
    validate_pkgbuild_payload( $relative, $text, $scan, $init_like );

    my $srcinfo_relative = srcinfo_path($relative);

    my $srcinfo_text = read_required($srcinfo_relative);
    validate_srcinfo(
        $srcinfo_relative,
        $srcinfo_text,
        {
            version        => $version,
            digest         => $digest,
            pkgrel         => $pkgrel,
            pkgbase        => $pkgbase,
            package_names  => \@package_names,
            sources        => \@expanded,
            checksums      => $checksum_values,
            source_records => $records,
        }
    ) if defined $srcinfo_text;

    return {
        relative      => $relative,
        root_name     => $root_name,
        init_like     => $init_like,
        git_like      => $git_like,
        package_names => \@package_names,
        pkgbase       => $pkgbase,
    };
}

sub srcinfo_rows {
    my ( $relative, $text ) = @_;
    my @records;
    my $line_no = 0;
    for my $raw_line ( split /\n/x, $text, -1 ) {
        ++$line_no;
        my $line = $raw_line;
        $line =~ s/\r\z//x;
        if ( $line =~ /\A\s*\#/x ) {
            next;
        }
        if ( $line =~ /\A\s*\z/x ) {
            push @records, { line_no => $line_no, blank => 1 };
            next;
        }
        if ( $line =~ /\A\s*([A-Za-z0-9_]+)\s*=\s*(.*?)\s*\z/x ) {
            push @records, { line_no => $line_no, key => $1, value => $2 };
            next;
        }
        add_error( $relative, "line $line_no: malformed .SRCINFO line" );
    }
    return @records;
}

sub srcinfo_sections {
    my ( $relative, $version, $pkgrel, @records ) = @_;
    my @sections = (
        {
            name    => 'base',
            fields  => {},
            sources => [],
            sums    => [],
            depends => [],
            options => []
        }
    );
    my $current = $sections[0];
    my @seen_pkgname;
    my @all_pkgver;
    my @all_pkgrel;
    for my $item_row (@records) {
        next if $item_row->{blank};
        my ( $key, $value ) = ( $item_row->{key}, $item_row->{value} );
        if ( $key eq 'pkgname' ) {
            push @seen_pkgname, $value;
            push @sections,
              {
                name    => "pkgname:$value",
                fields  => {},
                sources => [],
                sums    => [],
                depends => [],
                options => []
              };
            $current = $sections[-1];
            next;
        }
        if ( $key eq 'depends' ) {
            push @{ $current->{depends} }, $value;
            next;
        }
        if ( $key eq 'options' ) {
            push @{ $current->{options} }, $value;
            next;
        }
        if ( $key eq 'pkgbase' && $current == $sections[0] ) {
            if ( exists $current->{fields}{$key} ) {
                add_error( $relative,
                    "line $item_row->{line_no}: duplicate pkgbase field" );
            }
            $current->{fields}{$key} = $value;
            next;
        }
        if ( $key eq 'pkgver' ) {
            push @all_pkgver, $value;
            if ( $value !~ $VERSION_PATTERN ) {
                add_error( $relative,
                    "line $item_row->{line_no}: invalid pkgver '$value'" );
            }
            elsif ( $value ne $version ) {
                add_error( $relative,
"line $item_row->{line_no}: pkgver is $value, expected $version"
                );
            }
            next;
        }
        if ( $key eq 'pkgrel' ) {
            push @all_pkgrel, $value;
            if ( $value !~ $PKGREL_PATTERN ) {
                add_error( $relative,
                    "line $item_row->{line_no}: invalid pkgrel '$value'" );
            }
            elsif ( defined $pkgrel && $value ne $pkgrel ) {
                add_error( $relative,
"line $item_row->{line_no}: pkgrel is $value, expected $pkgrel"
                );
            }
            next;
        }
        if ( $key eq 'source' ) {
            push @{ $current->{sources} }, $item_row;
            next;
        }
        if ( $key eq 'sha256sums' ) {
            push @{ $current->{sums} }, $item_row;
            next;
        }
    }
    add_error( $relative, 'missing pkgver field' ) unless @all_pkgver;
    add_error( $relative, 'missing pkgrel field' ) unless @all_pkgrel;
    return ( \@sections, \@seen_pkgname );
}

sub validate_srcinfo_names {
    my ( $relative, $pkgbase, $package_names, $section_list, $seen_names ) = @_;
    my @sections     = @{$section_list};
    my @seen_pkgname = @{$seen_names};
    my $base         = $sections[0];
    if ( !exists $base->{fields}{pkgbase} ) {
        add_error( $relative, 'missing pkgbase field' );
    }
    else {
        add_error( $relative,
            "pkgbase is $base->{fields}{pkgbase}, expected "
              . ( $pkgbase // '' ) )
          if defined $pkgbase
          && $base->{fields}{pkgbase} ne $pkgbase
          && !grep { $_ eq $base->{fields}{pkgbase} } @{$package_names};
    }
    if ( !@seen_pkgname ) {
        add_error( $relative, 'missing pkgname field' );
    }
    elsif (
        join( "\0", sort @seen_pkgname ) ne
        join( "\0", sort @{$package_names} ) )
    {
        add_error( $relative,
                'pkgname list is '
              . join( ', ', @seen_pkgname )
              . ', expected '
              . join( ', ', @{$package_names} ) );
    }
    return;
}

sub validate_srcinfo_options {
    my ( $relative, $pkgbase, $package_names, @sections ) = @_;
    my $srcinfo_identity =
      lc join( ' ', @{$package_names}, ( $pkgbase // '' ) );
    my $srcinfo_init_like = $srcinfo_identity =~ $init_identity ? 1 : 0;
    if ( !$srcinfo_init_like ) {
        my $base_options = $sections[0]{options} // [];
        add_error( $relative,
            'missing .SRCINFO options = !debug for the non-debug split' )
          unless grep { $_ eq '!debug' } @{$base_options};
    }
    for my $tui_package ( grep { /(?:^|-)tui\z/x } @{$package_names} ) {
        my ($section) =
          grep { $_->{name} eq "pkgname:$tui_package" } @sections;
        if ( !defined $section ) {
            add_error( $relative,
                "missing .SRCINFO section for TUI package $tui_package" );
            next;
        }
        my $section_depends = $section->{depends} // [];
        add_error( $relative,
            "$tui_package .SRCINFO depends must include hicolor-icon-theme" )
          unless grep { $_ eq 'hicolor-icon-theme' } @{$section_depends};
    }
    return;
}

sub validate_srcinfo_checksums {
    my ( $relative, $expected_checksums, $source_records, $digest, @sums ) = @_;
    if ( @sums != @{$expected_checksums} ) {
        add_error( $relative,
                'sha256sums list has '
              . scalar(@sums)
              . ' entries, expected '
              . scalar( @{$expected_checksums} ) );
    }
    else {
        for my $index ( 0 .. $#sums ) {
            my $item_row = $source_records->[$index] // {};
            my $actual   = $sums[$index]->{value};
            my $expected = $expected_checksums->[$index];
            if ( $item_row->{vcs} ) {
                add_error( $relative,
"line $sums[$index]->{line_no}: VCS sha256sums is $actual, expected SKIP"
                ) unless uc($actual) eq 'SKIP';
            }
            elsif ( $item_row->{release_like} ) {
                add_error( $relative,
"line $sums[$index]->{line_no}: sha256sums is $actual, expected "
                      . ( $digest // $expected ) )
                  unless defined $digest
                  && lc($actual) eq $digest;
            }
        }
    }
    return;
}

sub validate_srcinfo {
    my ( $relative, $text, $expected_fields ) = @_;
    my ( $version, $digest, $pkgrel, $pkgbase, $package_names,
        $expected_sources, $expected_checksums, $source_records )
      = @{$expected_fields}{
        qw(version digest pkgrel pkgbase package_names
          sources checksums source_records)
      };

    my @records = srcinfo_rows( $relative, $text );

    my ( $section_list, $seen_names ) =
      srcinfo_sections( $relative, $version, $pkgrel, @records );

    validate_srcinfo_names( $relative, $pkgbase, $package_names, $section_list,
        $seen_names );
    validate_srcinfo_options( $relative, $pkgbase, $package_names,
        @{$section_list} );

    for my $section ( @{$section_list} ) {
        my $name    = $section->{name};
        my @sources = @{ $section->{sources} };
        my @sums    = @{ $section->{sums} };
        next if $name ne 'base' && !@sources && !@sums;
        if ( @sources != @sums ) {
            add_error( $relative,
                "source and sha256sums line counts differ in $name" );
            next;
        }
        if ( $name eq 'base' ) {
            if ( @sources != @{$expected_sources} ) {
                add_error( $relative,
                        'source list has '
                      . scalar(@sources)
                      . ' entries, expected '
                      . scalar( @{$expected_sources} ) );
            }
            else {
                for my $index ( 0 .. $#sources ) {
                    add_error( $relative,
                            "line $sources[$index]->{line_no}: source is "
                          . "$sources[$index]->{value}, expected "
                          . $expected_sources->[$index] )
                      unless $sources[$index]->{value} eq
                      $expected_sources->[$index];
                }
            }
            validate_srcinfo_checksums( $relative, $expected_checksums,
                $source_records, $digest, @sums );
        }
        else {
            if (@sources) {
                for my $index ( 0 .. $#sources ) {
                    my $item_row = $source_records->[$index];
                    next unless defined $item_row;
                    add_error( $relative,
                            "line $sources[$index]->{line_no}: source is "
                          . "$sources[$index]->{value}, expected "
                          . $expected_sources->[$index] )
                      unless $sources[$index]->{value} eq
                      $expected_sources->[$index];
                }
            }
        }
    }
    return;
}

sub validate_srcinfo_pairs {
    my @srcinfo_files;
    list_files_recursive( 'contrib/arch', qr/\A\.SRCINFO(?:[.-].+)?\z/x,
        \@srcinfo_files );
    list_files_recursive( 'contrib/artix', qr/\A\.SRCINFO(?:[.-].+)?\z/x,
        \@srcinfo_files );
    for my $srcinfo ( sort @srcinfo_files ) {
        my $directory = dirname($srcinfo);
        my @paired;
        list_files_recursive( $directory,
            qr/\APKGBUILD(?:[.-][A-Za-z0-9._-]+)?\z/x, \@paired );
        my $base    = basename($srcinfo);
        my $matched = 0;
        my $suffix  = '';
        if ( $base =~ /\A\.SRCINFO(?:[.-](.+))?\z/x ) {
            $suffix = defined $1 ? $1 : '';
        }
        for my $pkgbuild (@paired) {
            my $name = basename($pkgbuild);
            $matched = 1 if $name eq 'PKGBUILD' && length($suffix) == 0;
            $matched = 1
              if $name =~ /\APKGBUILD[.-]\Q$suffix\E\z/x
              && length($suffix);
        }
        add_error( $srcinfo, 'orphan .SRCINFO without a paired PKGBUILD' )
          unless $matched;
    }
    return;
}

sub validate_arch_artix {
    my ( $version, $digest ) = @_;
    my @pkgbuilds;
    for my $root_name (qw(arch artix)) {
        my @found;
        list_files_recursive( "contrib/$root_name",
            qr/\APKGBUILD(?:[.-][A-Za-z0-9._-]+)?\z/x, \@found );
        push @pkgbuilds,
          map { { relative => $_, root_name => $root_name } } @found;
        if ( !@found ) {
            add_error( "contrib/$root_name",
                'missing PKGBUILD and .SRCINFO packaging inventory' );
        }
    }
    if ( !defined $digest ) {
        for my $entry (@pkgbuilds) {
            add_error( $entry->{relative},
'cannot determine expected source checksum from contrib/rpm/source.sha256'
            );
        }
        return;
    }
    my @inventory;
    for my $entry ( sort { $a->{relative} cmp $b->{relative} } @pkgbuilds ) {
        my $relative = $entry->{relative};
        my $text     = read_required($relative);
        next unless defined $text;
        push @inventory,
          validate_pkgbuild_file( $relative, $text, $version, $digest,
            $entry->{root_name} );
    }
    my $has_arch_stable =
      grep { $_->{root_name} eq 'arch' && !$_->{git_like} && !$_->{init_like} }
      @inventory;
    my $has_artix_base =
      grep { $_->{root_name} eq 'artix' && !$_->{init_like} && !$_->{git_like} }
      @inventory;
    my $has_artix_init =
      grep { $_->{root_name} eq 'artix' && $_->{init_like} } @inventory;
    add_error( 'contrib/arch', 'missing stable (non-VCS) Arch PKGBUILD' )
      unless $has_arch_stable;
    add_error( 'contrib/artix', 'missing Artix base PKGBUILD' )
      unless $has_artix_base;
    add_error( 'contrib/artix', 'missing Artix init/service PKGBUILD' )
      unless $has_artix_init;
    validate_srcinfo_pairs();

    return;
}

sub validate_recipe_commands {
    my ( $relative, $code, $line_no ) = @_;
    if ( $code =~ /(?:\A|[;&|]\s*|\s)(?:emake|gmake|make)(?=\s|\z)/x ) {
        add_error( $relative,
            "line $line_no: GNU make invocation is forbidden" );
    }
    if ( $code =~ /\b(?:curl|wget)\b/x ) {
        add_error( $relative,
            "line $line_no: network download command is forbidden" );
    }
    my $fetcher =
      qr/fetch(?:url|git|Tarball|FromGitHub|zip)|url-fetch|git-fetch/x;
    if (   $code =~ /\b$fetcher\b/x
        || $code =~ /\bgit\s+(?:clone|fetch|pull)\b/x
        || $code =~ /\b(?:pip|pip3|cpanm|npm|yarn|cargo)\b/x )
    {
        add_error( $relative,
"line $line_no: hidden network fetch or package download is forbidden"
        );
    }
    return;
}

sub validate_recipe_hygiene {
    my ( $relative, $text, $kind ) = @_;
    return unless defined $text;
    my $python_kind = $kind eq 'guile' ? 'source' : 'recipe';
    check_no_python_or_inline( $relative, $text, $python_kind );
    my @lines = split /\n/x, $text, -1;
    for my $line_index ( 0 .. $#lines ) {
        my $line = $lines[$line_index];
        my $code = $line;
        if ( $kind eq 'guile' ) {
            $code =~ s/;.*\z//x;
        }
        else {
            $code = strip_hash_comment($line);
        }
        next unless $code =~ /\S/x;
        my $line_no = $line_index + 1;
        validate_recipe_commands( $relative, $code, $line_no );

        if (   $kind eq 'ebuild'
            && $code =~
            /\b(?:sha(?:1|256|512)|md5|blake2[bs]?|checksum|digest)\b/ix )
        {
            add_error( $relative,
                "line $line_no: embedded checksum metadata is forbidden" );
        }
        if (   $kind eq 'nix'
            && $code =~ /\b(?:sha(?:1|256|512)|hash|outputHash)\s*=/x )
        {
            add_error( $relative,
                "line $line_no: embedded fetch hash is forbidden" );
        }
        if (
            $kind eq 'guile'
            && ( $code =~
                /\(\s*(?:sha(?:1|256|512)|base32|url-fetch|git-fetch)\b/x
                || $code =~ /\bbase32\b/x )
          )
        {
            add_error( $relative,
                "line $line_no: embedded base32 origin hash is forbidden" );
        }
        if (   $code =~ /(?<![0-9a-fA-F])[0-9a-fA-F]{64}(?![0-9a-fA-F])/x
            || $code =~ /(?<![0-9a-fA-F])[0-9a-fA-F]{128}(?![0-9a-fA-F])/x )
        {
            add_error( $relative,
                "line $line_no: embedded hexadecimal digest is forbidden" );
        }
        if ( $code =~ /\b[0-9a-z]{32,}\b/x ) {
            add_error( $relative,
                "line $line_no: embedded base32-like digest is forbidden" );
        }
    }
    return;
}

sub validate_new_recipe_artifacts {
    for my $root_name (qw(contrib/gentoo contrib/nix contrib/guix)) {
        my @files;
        list_files_recursive( $root_name, undef, \@files );
        for my $relative ( sort @files ) {
            my $name = basename($relative);
            if (   $name eq 'Manifest'
                || $name eq 'distinfo'
                || $name =~ /\.lock\z/x )
            {
                add_error( $relative,
                    'fabricated manifest, distinfo or lockfile is forbidden' );
            }
            next unless $name =~ /\.(ebuild|nix|scm)\z/x;
            my $kind =
                $name =~ /\.ebuild\z/x ? 'ebuild'
              : $name =~ /\.nix\z/x    ? 'nix'
              :                          'guile';
            my $text = read_required($relative);
            validate_recipe_hygiene( $relative, $text, $kind )
              if defined $text;
        }
    }
    return;
}

sub validate_gentoo {
    my ($version) = @_;
    my $layout = read_required("$GENTOO_ROOT/metadata/layout.conf");
    if ( defined $layout ) {
        add_error( "$GENTOO_ROOT/metadata/layout.conf",
            'masters must be gentoo' )
          unless $layout =~ m{^\s*masters\s*=\s*gentoo\s*$}mx;
        add_error(
            "$GENTOO_ROOT/metadata/layout.conf",
            'thin-manifests must be true'
        ) unless $layout =~ m{^\s*thin-manifests\s*=\s*true\s*$}mx;
    }
    my $repo = read_required("$GENTOO_ROOT/profiles/repo_name");
    if ( defined $repo ) {
        add_error( "$GENTOO_ROOT/profiles/repo_name",
            'repo_name must be openi2pd' )
          unless $repo =~ m{\A\s*openi2pd\s*\z}x;
    }
    my $metadata = read_required($GENTOO_METADATA);
    if ( defined $metadata ) {
        for my $token (
            '<pkgmetadata>',
            '<longdescription>',
            '<upstream>',
            '<flag name="systemd">',
            '<remote-id type="github">daviduhden/openi2pd</remote-id>',
            '<email>'
          )
        {
            require_token( $GENTOO_METADATA, $metadata, $token,
                'package metadata element' );
        }
    }
    my $group = read_required($GENTOO_GROUP);
    if ( defined $group ) {
        for my $token ( 'EAPI=8', 'inherit acct-group', 'ACCT_GROUP_ID=-1' ) {
            require_token( $GENTOO_GROUP, $group, $token,
                'account-group contract' );
        }
    }
    my $user = read_required($GENTOO_USER);
    if ( defined $user ) {
        for my $token (
            'EAPI=8',          'inherit acct-user',
            'ACCT_USER_ID=-1', 'ACCT_USER_GROUPS=(i2pd)',
            'ACCT_USER_HOME=/var/lib/i2pd'
          )
        {
            require_token( $GENTOO_USER, $user, $token,
                'account-user contract' );
        }
    }
    my $ebuild_relative = "$GENTOO_EBUILD_DIR/openi2pd-$version.ebuild";
    my $ebuild          = read_required($ebuild_relative);
    if ( defined $ebuild ) {
        for my $token (
            'EAPI=8',
            'inherit cmake',
            'CMAKE_MAKEFILES_GENERATOR=Ninja',
            'CMAKE_USE_DIR="${S}/build"',
            'dev-build/ninja',
            'IUSE="systemd"',
            'KEYWORDS=""',
            'SLOT="0"',
            'LICENSE="BSD-3-Clause"',
'SRC_URI="https://github.com/daviduhden/openi2pd/releases/download/v${PV}/openi2pd-${PV}-source.tar.gz"',
            '!net-vpn/i2pd',
            'acct-group/i2pd',
            'acct-user/i2pd',
            'dev-lang/perl',
            'dev-libs/boost',
            'dev-libs/openssl',
            'net-libs/miniupnpc',
            'sys-libs/ncurses',
            'sys-libs/zlib',
            'local service_manager="openrc"',
            'use systemd && service_manager="systemd"',
            '-DI2PD_SERVICE_MANAGER=${service_manager}',
            '-DI2PD_INSTALL_CONFIG=ON',
            '-DWITH_BINARY=ON',
            '-DWITH_LIBRARY=OFF',
            '-DI2PD_BUILD_TUI=ON',
            '-DI2PD_BUILD_TOOLS=ON',
            'cmake_src_configure',
            'cmake_src_install'
          )
        {
            require_token( $ebuild_relative, $ebuild, $token,
                'Gentoo ebuild contract' );
        }
        my $auto_start = qr/rc-update\s+add|rc-service\s+start/x;
        add_error( $ebuild_relative,
            'ebuild must not enable or start a service during installation' )
          if $ebuild =~ /\b(?:systemctl\s+enable|$auto_start)\b/x;
    }
    my @found;
    list_files_recursive( $GENTOO_EBUILD_DIR, qr/\.ebuild\z/x, \@found );
    for my $relative ( sort @found ) {
        my $name = basename($relative);
        add_error( $relative,
"unexpected versioned ebuild $name; expected openi2pd-$version.ebuild"
          )
          if $name =~ /\Aopeni2pd-/x
          && $name ne "openi2pd-$version.ebuild";
    }
    return;
}

sub validate_nix {
    my ($version) = @_;
    my $package = read_required($NIX_PACKAGE);
    if ( defined $package ) {
        for my $token (
            'stdenv.mkDerivation',         'pname = "openi2pd"',
            'src ? lib.cleanSourceWith',   'src = ../..;',
            'inherit version src',         'builtins.elem (baseNameOf path)',
            '".git" ".agents" "AGENTS.md"',
            'nativeBuildInputs',           'cmake',
            'ninja',                       'cmakeBuildDir = "build-nix"',
            'cmakeDir = "../build"',       'perl',
            'buildInputs',                 'boost',
            'openssl',                     'zlib',
            'miniupnpc',                   'ncurses',
            'licenses.bsd3',               'platforms.linux',
            '-DWITH_BINARY=ON',            '-DWITH_LIBRARY=OFF',
            '-DI2PD_BUILD_TUI=ON',         '-DI2PD_BUILD_TOOLS=ON',
            '-DI2PD_INSTALL_DOCS=ON',      '-DI2PD_INSTALL_CONFIG=OFF',
            '-DI2PD_SERVICE_MANAGER=none', '-DBUILD_TESTING=OFF',
            'withOpenpgp ? false',         'withOpenpgp requires withMail',
            'withOpenpgp requires pkg-config, gpgme and gnupg',
            'lib.optional (withOtr || withOpenpgp) pkg-config',
            'lib.optionals withOpenpgp [ gpgme gnupg ]',
            '(lib.cmakeBool "I2PD_WITH_OPENPGP" withOpenpgp)',
            '(lib.cmakeBool "CMAKE_EXPORT_COMPILE_COMMANDS" (withIrc || withOpenpgp))',
            'I2PD_HAVE_OPENPGP=1',         'I2PD_HAVE_GPGME_IMPORT=1',
            'test "$importStatus" = 0'
          )
        {
            require_token( $NIX_PACKAGE, $package, $token,
                'Nix package contract' );
        }
        my @versions =
          $package =~ /\bversion\s*\?\s*"([0-9]+\.[0-9]+\.[0-9]+)"/gx;
        add_error( $NIX_PACKAGE,
            'missing or duplicate version parameter default' )
          unless @versions == 1;
        if ( @versions == 1 && $versions[0] ne $version ) {
            add_error( $NIX_PACKAGE,
                "version $versions[0] does not match $version" );
        }
        add_error( $NIX_PACKAGE,
            'package expression must not own /etc or /var paths' )
          if index( $package, '/etc/' ) >= 0 || index( $package, '/var/' ) >= 0;
    }
    my $module = read_required($NIX_MODULE);
    if ( defined $module ) {
        for my $token (
            'options.services.openi2pd',
            'enable = lib.mkEnableOption',
            'lib.mkIf cfg.enable',
            'package = lib.mkOption',
            'systemd.services.i2pd',
            'description = "OpenI2Pd I2P router"',
            'wantedBy = [ "multi-user.target" ]',
            'users.groups.i2pd',
            'users.users.i2pd',
            'isSystemUser = true',
            'group = "i2pd"',
            'home = "/var/lib/i2pd"',
            'Type = "exec"',
            'User = "i2pd"',
            'Group = "i2pd"',
            'WorkingDirectory = "/var/lib/i2pd"',
            'StateDirectory = "i2pd"',
            'StateDirectoryMode = "0700"',
            'RuntimeDirectory = "i2pd"',
            'RuntimeDirectoryMode = "0700"',
            'LogsDirectory = "i2pd"',
            'LogsDirectoryMode = "0700"',
            'UMask = "0077"',
            '--conf=/etc/i2pd/i2pd.conf',
            '--tunconf=/etc/i2pd/tunnels.conf',
            '--tunnelsdir=/etc/i2pd/tunnels.conf.d',
            '--certsdir=${cfg.package}/share/i2pd/certificates',
            '--datadir=/var/lib/i2pd',
            '--pidfile=/run/i2pd/i2pd.pid',
            '--service',
            '--foreground',
            '--log=stdout',
            'KillSignal = "SIGINT"',
            'KillMode = "mixed"',
            'TimeoutStopSec = 660',
            'SendSIGKILL = true',
            'SuccessExitStatus = [ 75 ]',
            'RestartForceExitStatus = [ 75 ]',
            'Restart = "on-failure"',
            'LimitNOFILE = 8192',
            'NoNewPrivileges = true',
            'ProtectKernelLogs = true',
            'MemoryDenyWriteExecute = true',
            'RestrictAddressFamilies = [ "AF_UNIX" "AF_INET" "AF_INET6" "AF_NETLINK" ]',
            'ProtectSystem = "strict"',
            'CapabilityBoundingSet = ""',
            'startLimitIntervalSec = 300',
            'startLimitBurst = 5',
            'environment.OPENI2PD_RESTART = "systemd-v1"',
            'ReadWritePaths = [ "/var/lib/i2pd" "/run/i2pd" ]',
            'SyslogIdentifier = "open-i2pd"'
          )
        {
            require_token( $NIX_MODULE, $module, $token,
                'NixOS module contract' );
        }
        for my $forbidden (
            '--daemon',      'sd_notify',
            'NOTIFY_SOCKET', 'Type = "notify"',
            'READY=1',       'systemctl enable',
            'PrivateDevices = true'
          )
        {
            add_error( $NIX_MODULE, "forbidden service option '$forbidden'" )
              if index( $module, $forbidden ) >= 0;
        }
    }
    return;
}

sub validate_guix {
    my ($version) = @_;
    my $package = read_required($GUIX_PACKAGE);
    if ( defined $package ) {
        for my $token (
            '(guix build-system cmake)',       'cmake-build-system',
            'apply invoke "cmake" "../build"', 'invoke "ninja" "install"',
            'define* (openi2pd-package',       'define-public openi2pd',
            '(name "openi2pd")',               '(source source)',
            'local-file',                      '#:tests? #f',
            '#:select?',                       'member (basename path)',
            '".git" ".agents" "AGENTS.md"',
            'native-inputs',                   'cmake',
            'ninja',                           'perl',
            'inputs',                          'boost',
            'miniupnpc',                       'ncurses',
            'openssl',                         'zlib',
            'bsd-3-clause',                    '"-GNinja"',
            '"-DWITH_BINARY=ON"',              '"-DWITH_LIBRARY=OFF"',
            '"-DI2PD_BUILD_TUI=ON"',           '"-DI2PD_BUILD_TOOLS=ON"',
            '"-DI2PD_INSTALL_DOCS=ON"',        '"-DI2PD_INSTALL_CONFIG=OFF"',
            '"-DI2PD_SERVICE_MANAGER=none"',
            '(gnu packages gnupg)',            '(openpgp? #f)',
            '(and openpgp? (not mail?))',
            'OpenPGP requires the mail client',
            q{#$(if openpgp? "-DI2PD_WITH_OPENPGP=ON" "-DI2PD_WITH_OPENPGP=OFF")},
            q{#$(if (or irc? openpgp?) "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"},
            '(if (or otr? openpgp?)',
            q{(if openpgp? (list gpgme-2 gnupg) '())},
            'I2PD_HAVE_OPENPGP=1',             'I2PD_HAVE_GPGME_IMPORT=1',
            'Unexpected OpenPGP provider selection'
          )
        {
            require_token( $GUIX_PACKAGE, $package, $token,
                'Guix package contract' );
        }
        add_error( $GUIX_PACKAGE,
            'Guix OpenPGP must select gpgme-2 instead of the 1.x gpgme alias' )
          if index( $package, '(specification->package "gpgme")' ) >= 0;
        my @versions = $package =~ /\(version\s+"([0-9]+\.[0-9]+\.[0-9]+)"\)/gx;
        add_error( $GUIX_PACKAGE, 'missing or duplicate version default' )
          unless @versions == 1;
        if ( @versions == 1 && $versions[0] ne $version ) {
            add_error( $GUIX_PACKAGE,
                "version $versions[0] does not match $version" );
        }
        add_error( $GUIX_PACKAGE,
            'package expression must not own /etc or /var paths' )
          if index( $package, '/etc/' ) >= 0 || index( $package, '/var/' ) >= 0;
    }
    my $service = read_required($GUIX_SERVICE);
    if ( defined $service ) {
        for my $token (
            'shepherd-root-service-type', 'service-type',
            'shepherd-service',           'openi2pd-service-type',
            'openi2pd-configuration',     '(provision \'(i2pd))',
            'user-account',               'user-group',
            '(name "i2pd")',              '(group "i2pd")',
            'activation-service-type',    '/etc/i2pd/i2pd.conf',
            '/etc/i2pd/tunnels.conf',     '/etc/i2pd/tunnels.conf.d',
            '/var/lib/i2pd',              '/run/i2pd',
            '/var/log/i2pd',              'share/i2pd/certificates',
            '#:user "i2pd"',              '#:group "i2pd"',
            '--service',                  '--foreground',
            '--log=syslog',               'make-kill-destructor SIGINT',
            '#:grace-period 660',         '#o700'
          )
        {
            require_token( $GUIX_SERVICE, $service, $token,
                'Guix service contract' );
        }
        for my $forbidden (
            '--daemon',      'sd_notify',
            'NOTIFY_SOCKET', 'systemctl enable',
            'register-services'
          )
        {
            add_error( $GUIX_SERVICE, "forbidden service option '$forbidden'" )
              if index( $service, $forbidden ) >= 0;
        }
    }
    return;
}

sub validate_openpgp_packaging_docs {
    my %required_tokens = (
        'README.md' => [
            'I2PD_WITH_OPENPGP=ON', '--with openpgp',
            'withOpenpgp = true;',  '#:openpgp? #t',
            'i2pd-mail-openpgp'
        ],
        'FEDORA.md' => [
            '--with openpgp',        'pkgconfig(gpgme) >= 2.3.1',
            'gnupg2 >= 2.4.6',       'i2pd-mail-openpgp',
            '2.0.1-6.fc44'
        ],
        'COMPATIBILITY.md' => [ 'OpenPGP', 'gpgme-2', '2.0.1-6.fc44' ],
    );
    for my $name ( sort keys %required_tokens ) {
        my $relative = "docs/packaging/$name";
        my $text     = read_required($relative);
        next unless defined $text;
        for my $token ( @{ $required_tokens{$name} } ) {
            require_token( $relative, $text, $token,
                'OpenPGP packaging contract' );
        }
    }
    return;
}

sub validate_new_packaging_docs {
    my %required_tokens = (
        'GENTOO.md' => [
            'contrib/gentoo', 'KEYWORDS=""',
            'Manifest',       'acct-user/i2pd',
            '!net-vpn/i2pd',  '-DI2PD_SERVICE_MANAGER',
            'OpenRC',         'systemd'
        ],
        'NIX.md' => [
            'contrib/nix',       'WITH_LIBRARY=OFF',
            'services.openi2pd', 'i2pd.service',
            'KillMode=mixed',    'TimeoutStopSec=660',
            'flake.lock',        'withOpenpgp = true;',
            'gpgme',             'gnupg', 'I2PD_HAVE_OPENPGP=1', '2.3.1'
        ],
        'GUIX.md' => [
            'contrib/guix', 'cmake-build-system',
            'shepherd-root-service-type', 'SIGINT', '660', 'local-file', '0700',
            '#:openpgp? #t', 'gpgme-2', 'gnupg', 'I2PD_HAVE_OPENPGP=1', '2.3.1'
        ],
        'WINDOWS.md' => [
            'openi2pd.chm',     'i2pdctl',
            'runtime-licenses', '%APPDATA%',
            'build_mingw.cmd',  'Windows 10',
            'x86_64'
        ],
        'FREEBSD.md' =>
          [ 'CMake', 'FreeBSD', 'rc.d', 'pledge', 'Blocked', 'not supported',
            'I2PD_EXPERIMENTAL_UNIX', 'Capsicum', 'SCM_CREDS2' ],
        'NETBSD.md' =>
          [ 'CMake', 'NetBSD', 'rc.d', '/usr/pkg', 'I2PD_EXPERIMENTAL_UNIX',
            'not supported' ],
        'MACOS.md' => [
            'CMake',   'Darwin', 'launchd', 'depends_on :linux',
            'Blocked', 'not supported', 'I2PD_EXPERIMENTAL_UNIX', 'SOCK_SEQPACKET'
        ],
    );
    for my $name (@NEW_PACKAGING_DOCS) {
        my $relative = "docs/packaging/$name";
        my $text     = read_required($relative);
        next unless defined $text;
        for my $status ( 'Source review only.',
            'Build and runtime tests are pending' )
        {
            require_token( $relative, $text, $status, 'static-only status' );
        }
        add_error( $relative, 'must not claim validated by CI' )
          if $text =~ /validated\s+by\s+CI/ix;
        add_error( $relative, 'must not claim live validation passed' )
          if $text =~ /live\s+validation\s+passed/ix;
        for my $token ( @{ $required_tokens{$name} // [] } ) {
            require_token( $relative, $text, $token,
                'required packaging contract token' );
        }
    }
    return;
}

sub parse_markdown_links {
    my ($text) = @_;
    my @links;
    while ( $text =~ /\[[^\]]*\]\(([^)]+)\)/gx ) {
        my $target = $1;
        $target =~ s/\A<|\>\z//gx;
        $target =~ s/\s+"[^"]*"\z//x;
        push @links, $target;
    }
    return @links;
}

sub normalize_relative_path {
    my ( $base_relative, $target ) = @_;
    my @segments = grep { length && $_ ne '.' } split m{/}x, $base_relative;
    for my $segment ( split m{/}x, $target ) {
        next if $segment eq '' || $segment eq '.';
        if ( $segment eq '..' ) {
            pop @segments if @segments;
        }
        else {
            push @segments, $segment;
        }
    }
    return join '/', @segments;
}

sub validate_packaging_navigation {
    my (@packaging_docs) = @_;
    my $mkdocs = read_required('docs/mkdocs.yml');
    my %nav_targets;
    if ( defined $mkdocs ) {
        my $in_nav  = 0;
        my $line_no = 0;
        for my $raw_line ( split /\n/x, $mkdocs, -1 ) {
            ++$line_no;
            my $line = $raw_line;
            $line =~ s/\r\z//x;
            if ( $line =~ /\Anav:\s*\z/x ) {
                $in_nav = 1;
                next;
            }
            if ( $in_nav && $line =~ /\A[A-Za-z0-9_]/x ) {
                $in_nav = 0;
            }
            next unless $in_nav;
            if ( $line =~ /\A\s*-\s*[^:]+:\s*(\S+)\s*\z/x ) {
                my $target = $1;
                $nav_targets{$target} = 1;
                if ( $target =~ /\.md\z/x ) {
                    add_error( 'docs/mkdocs.yml',
"line $line_no: navigation target docs/$target is missing"
                    ) unless path_exists("docs/$target");
                }
            }
        }
        for my $doc (@packaging_docs) {
            ( my $nav_name = $doc ) =~ s{\Adocs/}{}x;
            add_error( $doc,
                'packaging document is not listed in docs/mkdocs.yml nav' )
              unless $nav_targets{$nav_name};
        }
    }
    return;
}

sub validate_docs {
    my @packaging_docs;
    list_files_recursive( 'docs/packaging', qr/\.md\z/x, \@packaging_docs );
    if ( !@packaging_docs ) {
        add_error( 'docs/packaging', 'missing packaging documentation files' );
    }
    for my $required (@REQUIRED_PACKAGING_DOCS) {
        my $relative = "docs/packaging/$required";
        add_error( $relative, 'missing required packaging documentation file' )
          unless path_exists($relative);
    }
    validate_packaging_navigation(@packaging_docs);

    for my $doc (@packaging_docs) {
        my $text = read_required($doc);
        next unless defined $text;
        my $doc_directory = dirname($doc);
        for my $link ( parse_markdown_links($text) ) {
            next if $link =~ m{\A(?:https?:|mailto:|\#|/)}ix;
            my $clean = $link;
            $clean =~ s/[#?].*\z//x;
            next unless length $clean;
            my $resolved = normalize_relative_path( $doc_directory, $clean );
            add_error( $doc, "relative link target $link is missing" )
              unless path_exists($resolved);
        }
    }
    return;
}

sub validate_man_and_cli {
    my ($version) = @_;
    for my $page (@MAN_PAGES) {
        my $relative = "man/$page.1";
        my $text     = read_required($relative);
        next unless defined $text;
        my @versions = $text =~ /^\.Os[ \t]+OpenI2Pd[ \t]+(\S+)[ \t]*$/mgx;
        add_error( $relative, 'missing or duplicate .Os OpenI2Pd version' )
          unless @versions == 1;
        if ( @versions == 1 ) {
            add_error( $relative,
                ".Os version $versions[0] does not match $version" )
              unless $versions[0] eq $version;
        }
    }
    for my $tool (@NATIVE_TOOLS) {
        my $relative = "man/$tool.1";
        my $text     = read_required($relative);
        next unless defined $text;
        add_error( $relative, 'man alias must reference man1/openi2pd-tools.1' )
          unless $text =~ /^\.so\s+man1\/openi2pd-tools[.]1\s*$/mx;
    }
    my $ctl_text = read_required($I2PDCTL);
    if ( defined $ctl_text ) {
        my @versions =
          $ctl_text =~ /^my[ ]\$VERSION[ ]=[ ]'([^']+)';[ \t]*$/mgx;
        add_error( $I2PDCTL, 'missing or duplicate my $VERSION' )
          unless @versions == 1;
        if ( @versions == 1 ) {
            add_error( $I2PDCTL,
                "VERSION $versions[0] does not match $version" )
              unless $versions[0] eq $version;
        }
    }
    return;
}

sub validate_android {
    my ($version) = @_;
    return unless path_exists($ANDROID_BUILD_GRADLE);
    my $text = read_required($ANDROID_BUILD_GRADLE);
    return unless defined $text;
    my @names = $text =~ /^\s*versionName\s+"([^"]+)"\s*$/mgx;
    add_error( $ANDROID_BUILD_GRADLE, 'missing or duplicate versionName' )
      unless @names == 1;
    if ( @names == 1 ) {
        add_error( $ANDROID_BUILD_GRADLE,
            "versionName $names[0] does not match $version" )
          unless $names[0] eq $version;
    }
    my ( $major, $minor, $micro ) = split /\./x, $version, 3;
    my $base  = $major * 1_000_000 + $minor * 10_000 + $micro * 100;
    my @codes = $text =~ /^\s*versionCode\s+([0-9]+)\s*$/mgx;
    my @base_codes =
      $text =~ /^\s*def\s+i2pdBaseVersionCode\s*=\s*([0-9]+)\s*$/mgx;
    add_error( $ANDROID_BUILD_GRADLE, 'missing or duplicate versionCode' )
      unless @codes == 1;
    add_error( $ANDROID_BUILD_GRADLE,
        'missing or duplicate i2pdBaseVersionCode' )
      unless @base_codes == 1;
    if ( @codes == 1 && $codes[0] ne "$base" ) {
        add_error( $ANDROID_BUILD_GRADLE,
            "versionCode $codes[0] does not match $base" );
    }
    if ( @base_codes == 1 && $base_codes[0] ne "$base" ) {
        add_error( $ANDROID_BUILD_GRADLE,
            "i2pdBaseVersionCode $base_codes[0] does not match $base" );
    }
    add_error( $ANDROID_BUILD_GRADLE,
        'missing expected ABI version-code offsets' )
      if index( $text, q{def i2pdAbiCodes = ['arm64-v8a': 3, 'x86_64': 4]} ) <
      0;

    if ( $text =~ /['"](?:armeabi-v7a|x86)['"]/x ) {
        add_error( $ANDROID_BUILD_GRADLE,
            'unsupported 32-bit Android ABI selector remains' );
    }
    add_error( $ANDROID_BUILD_GRADLE, 'universal APK output must be enabled' )
      unless $text =~ /^\s*universalApk\s*=\s*true\s*$/mx;
    return;
}

sub validate_required_files {
    for my $relative (@REQUIRED_PACKAGING_FILES) {
        if ( !path_exists($relative) ) {
            add_error( $relative, 'missing required packaging input' );
        }
    }
    for my $directory (qw(debian contrib scripts/packaging)) {
        next unless -d tree_path($directory);
        check_python_files_in_tree($directory);
    }
    return;
}

sub check_script_texts {
    my %seen;
    for my $relative (
        $DEBIAN_CONTROL,           $DEBIAN_RULES,
        $DEBIAN_DRIVER,            'debian/i2pd.install',
        'debian/i2pd-tui.install', 'debian/tests/smoke',
        'debian/tests/control',    $RPM_STABLE,
        $RPM_GIT,                  $RPM_STATIC,
        $FORMULA,                  $OPENBSD_MAKEFILE,
        $OPENBSD_INSTALLER,        'contrib/openbsd/port/PLIST'
      )
    {
        next if $seen{$relative}++;
        my $text = read_required($relative);
        next unless defined $text;
        my $kind =
            $relative =~ /\.sh\z/x               ? 'shell'
          : $relative =~ /\.rb\z/x               ? 'ruby'
          : $relative =~ /(?:Makefile|rules)\z/x ? 'makefile'
          : $relative =~ /\.spec\z/x             ? 'recipe'
          :                                        'source';
        check_no_python_or_inline( $relative, $text, $kind );
    }
    return;
}

sub validate_license_notice_paths {
    for my $relative (qw(LICENSE NOTICE tools/LICENSE docs/LICENSE)) {
        my $text = read_required($relative);
        next unless defined $text;
        add_error( $relative, 'license/notice file is empty' )
          unless length $text;
    }
    my $notice = read_required('NOTICE');
    if ( defined $notice ) {
        add_error( 'NOTICE', 'missing BSD-3-Clause license scope' )
          unless $notice =~ /BSD-3-Clause/x;
    }
    return;
}

sub validate_appstream_metadata {
    my $desktop = read_required($DESKTOP_ENTRY);
    if ( defined $desktop ) {
        my $desktop_name = 'Name=OpenI2Pd TUI';
        my $desktop_comment =
          'Comment=Monitor and control the running OpenI2Pd router in a terminal';
        my $desktop_name_pattern = qr/^\Q$desktop_name\E\s*$/mx;
        my $desktop_comment_pattern = qr/^\Q$desktop_comment\E\s*$/mx;
        for my $required (
            [ qr/^Type=Application\s*$/mx, 'Type=Application' ],
            [ $desktop_name_pattern, $desktop_name ],
            [ $desktop_comment_pattern, $desktop_comment ],
            [ qr/^Exec=i2pd-tui\s*$/mx, 'Exec=i2pd-tui' ],
            [ qr/^Icon=openi2pd\s*$/mx, 'Icon=openi2pd' ],
          )
        {
            add_error( $DESKTOP_ENTRY,
                "missing desktop entry field $required->[1]" )
              unless $desktop =~ $required->[0];
        }
    }
    my $metadata = read_required($APPSTREAM_METADATA);
    return unless defined $metadata;

    add_error( $APPSTREAM_METADATA,
        'must reference the project LICENSE in a header comment' )
      unless $metadata =~
      /\A(?:\s*<\?xml[^>]*\?>\s*)?<!--.*?\bLICENSE\b.*?-->/sx;

    my $desktop_id = basename($DESKTOP_ENTRY);
    for my $token (
        '<component type="desktop-application">',
        '</component>',
        '<id>dev.uhden.i2pd</id>',
        '<metadata_license>FSFAP</metadata_license>',
        '<project_license>BSD-3-Clause</project_license>',
        '<name>OpenI2Pd TUI</name>',
        '<summary>Monitor and control the running OpenI2Pd router in a terminal</summary>',
        '<description>',
        '</description>',
        "<launchable type=\"desktop-id\">$desktop_id</launchable>",
        '<provides>',
        '<binary>i2pd-tui</binary>',
        '</provides>',
        '<icon type="stock">openi2pd</icon>',
        "<url type=\"homepage\">$project_url</url>",
        "<url type=\"bugtracker\">$project_url/issues</url>",
      )
    {
        require_token( $APPSTREAM_METADATA, $metadata, $token,
            'AppStream metadata element' );
    }
    add_error( $APPSTREAM_METADATA, 'must not invent screenshots' )
      if $metadata =~ /<screenshots\b/ix;
    add_error( $APPSTREAM_METADATA, 'must not embed images or scripts' )
      if $metadata =~ /<(?:image|script)\b|data:image/ix;

    my %allowed_url = map { $_ => 1 } ( $project_url, "$project_url/issues" );
    while ( $metadata =~ m{(https?://[^\s<>"']+)}gx ) {
        my $url = $1;
        $url =~ s{[/.,;:]+\z}{}x;
        add_error( $APPSTREAM_METADATA, "unexpected URL $url" )
          unless $allowed_url{$url};
    }
    return;
}

my $default_root =
  abs_path( File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir ) );
my ( $root_arg, $help_flag );
Getopt::Long::Configure(qw(no_auto_abbrev no_ignore_case));
my $options_ok = GetOptionsFromArray(
    \@ARGV,
    'root=s' => \$root_arg,
    'help'   => \$help_flag,
);
if ( !$options_ok || @ARGV ) {
    usage_error('invalid arguments; use --help');
}
if ($help_flag) {
    print usage_text();
    exit 0;
}
my $requested_root = defined $root_arg ? $root_arg : $default_root;
my $resolved       = abs_path($requested_root);
if ( !defined $resolved || !-d $resolved || !-r $resolved ) {
    usage_error('--root must name a readable directory');
}
$root = $resolved;

validate_required_files();
my $version_header = read_required($PRODUCT_VERSION_HEADER);
my $version;
if ( defined $version_header ) {
    $version = parse_version_header( $PRODUCT_VERSION_HEADER, $version_header );
}
if ( !defined $version ) {
    my $message = 'cannot determine product version';
    print STDERR "check-packaging-inventory: $_\n" for @diagnostics;
    print STDERR "check-packaging-inventory: $message\n";
    exit 1;
}

validate_license_notice_paths();
validate_appstream_metadata();
check_script_texts();
my ( $source_digest, $archive_version ) = validate_rpm($version);
validate_debian($version);
validate_homebrew( $archive_version, $source_digest );
validate_openbsd($version);
validate_apparmor_profiles();
validate_arch_artix( $archive_version, $source_digest );
validate_new_recipe_artifacts();
validate_gentoo($version);
validate_nix($version);
validate_guix($version);
validate_new_packaging_docs();
validate_openpgp_packaging_docs();
validate_docs();
validate_man_and_cli($version);
validate_android($version);

if (@diagnostics) {
    print STDERR "check-packaging-inventory: $_\n" for @diagnostics;
    print STDERR 'check-packaging-inventory: found '
      . scalar(@diagnostics)
      . " packaging problem(s)\n";
    exit 1;
}
print "check-packaging-inventory: packaging inventory is consistent for "
  . "$version\n";
exit 0;

=head1 NAME

check-packaging-inventory.pl - read-only structural packaging inventory checker

=head1 SYNOPSIS

    perl scripts/packaging/check-packaging-inventory.pl [--root ROOT]
    perl scripts/packaging/check-packaging-inventory.pl --help

=head1 DESCRIPTION

Validates the maintained packaging inventory without compiling, building or
installing anything. The checker parses Debian control, changelog, install and
rules metadata; RPM spec fields, subpackages, scriptlets and file lists;
Homebrew formula assignments; OpenBSD port assignments, PLIST samples and
install mirrors; AppArmor profile headers, local includes and rule policy;
Arch and Artix PKGBUILD and .SRCINFO metadata; Gentoo overlay metadata,
account ebuilds and one-service ebuild contract; Nix/NixOS package and module
templates; GNU Guix package and Shepherd service templates; version parity
with F<libi2pd/version.h>; documentation inventory, navigation, status
wording and relative links; and license/notice installation paths. It also
rejects Python sources or invocations, inline interpreter source, GNU make
and hidden network downloads, fabricated hashes, Manifests, distinfo and
lockfiles in maintained packaging files.

For the 4.3.1 candidate, the verified 4.3.0 source digest pins Homebrew
and Pacman to the published 4.3.0 archive while the current RPM specs,
Debian changelog, platform templates and product files follow 4.3.1.
An archive with a different digest must match the product version.
The earlier 4.3.0/4.2.0 and 4.2.0/4.1.0 transitions remain accepted for
their fixtures.

Missing files are reported as diagnostics with exit status 1 so partially
assembled trees fail with clear paths rather than an execution error. The
checker is read-only, uses core Perl 5.16 modules only, performs no network or
shell invocation, and writes nothing to the tree or filesystem.

=head1 OUTPUT AND EXIT STATUS

The success summary goes to STDOUT. Diagnostics go to STDERR with the
C<check-packaging-inventory:> prefix. Exit status 0 means the inventory is
consistent; 1 means one or more packaging defects or missing files; 2 means
invalid command-line usage or an unreadable root directory.

=head1 DEPENDENCIES

Core Perl 5.16 modules: Cwd, File::Basename, File::Spec, FindBin and
Getopt::Long. No CPAN module, compiler, package manager, network access or
shell command is used.

=head1 PORTABILITY

Paths are assembled with File::Spec and diagnostics use repository-relative
C</> paths. Lexical file handles are used throughout. The checker is designed
for the OpenBSD base interpreter and Linux distribution Perl.

=cut
