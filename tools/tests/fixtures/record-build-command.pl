#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: recording command double for make driver regressions.

use 5.016;
use strict;
use warnings;
use File::Basename qw(basename);
use JSON::PP;

my $name = basename($0);
die "MOCK_LOG is required\n"
  unless defined $ENV{MOCK_LOG} && length $ENV{MOCK_LOG};
my $json_line = JSON::PP->new->canonical->encode(
    {
        name      => $name,
        args      => [@ARGV],
        destdir   => $ENV{DESTDIR}                    // '',
        parallel  => $ENV{CMAKE_BUILD_PARALLEL_LEVEL} // '',
        hardening => $ENV{DEB_BUILD_MAINT_OPTIONS}    // '',
    }
) . "\n";
open my $log, '>>', $ENV{MOCK_LOG} or die "mock log: $!\n";
print {$log} $json_line or die "mock log write: $!\n";
close $log              or die "mock log close: $!\n";
exit 23 if ( $ENV{MOCK_FAIL} // '' ) eq $name;

sub query_buildflags {
    die "unexpected flags query\n" unless @ARGV == 2 && $ARGV[0] eq '--get';
    print $ENV{ 'MOCK_' . $ARGV[1] } // '';
    return;
}

sub query_architecture {
    my %answers = (
        '-qDEB_HOST_ARCH'      => $ENV{MOCK_ARCH},
        '-qDEB_HOST_MULTIARCH' => $ENV{MOCK_MULTIARCH},
    );
    die "unexpected architecture query\n"
      unless @ARGV == 1 && defined $answers{ $ARGV[0] };
    print $answers{ $ARGV[0] };
    return;
}

sub query_package {
    die "unexpected provider package query\n"
      unless @ARGV == 3 && $ARGV[0] eq '-W'
      && $ARGV[1] eq '-f=${db:Status-Status} ${Version}';
    my %packages = (
        "libgpgme-dev:$ENV{MOCK_ARCH}" => $ENV{MOCK_GPGME_DEV},
        "$ENV{MOCK_ABI}:$ENV{MOCK_ARCH}" => $ENV{MOCK_GPGME_RUNTIME},
    );
    die "unexpected provider package\n" unless defined $packages{ $ARGV[2] };
    print $packages{ $ARGV[2] };
    return;
}

sub query_vendor {
    die "unexpected vendor query\n"
      unless @ARGV == 2 && $ARGV[0] eq '--is' && $ARGV[1] eq 'Debian';
    return;
}

sub query_dpkg {
    die "unexpected package operation\n"
      unless @ARGV == 4 && $ARGV[0] eq '--compare-versions' && $ARGV[2] eq 'ge';
    return;
}

sub query_pkgconf {
    die "unexpected pkg-config query\n"
      unless @ARGV == 2 && $ARGV[0] eq '--modversion' && $ARGV[1] eq 'gpgme'
      && defined $ENV{MOCK_GPGME_PC};
    if ( defined $ENV{PKG_CONFIG_PATH} && length $ENV{PKG_CONFIG_PATH} ) {
        die "unexpected package search path\n";
    }
    die "unexpected package search path\n"
      unless defined $ENV{PKG_CONFIG_PATH}
      && $ENV{PKG_CONFIG_LIBDIR} eq "/usr/lib/$ENV{MOCK_MULTIARCH}/pkgconfig:/usr/share/pkgconfig";
    print $ENV{MOCK_GPGME_PC};
    exit 23 if $ENV{MOCK_PC_ERROR_AFTER_OUTPUT};
    return;
}

my %queries = (
    'dpkg-buildflags'  => \&query_buildflags,
    'dpkg-architecture' => \&query_architecture,
    'dpkg-query'       => \&query_package,
    'dpkg-vendor'      => \&query_vendor,
    'dpkg'             => \&query_dpkg,
    'pkgconf'          => \&query_pkgconf,
);
my $query = $queries{$name};
$query->() if $query;
exit 0;

__END__

=head1 NAME

record-build-command.pl - record a mock command without its side effects

=head1 CONTRACT

The test copies this file into its private command directory under the
names of build/package programs. C<MOCK_LOG> selects the owned JSON-lines
log. Arguments and the selected environment fields are recorded exactly;
no build, install, network operation or subprocess is executed.

C<MOCK_FAIL> selects a command name that exits 23. The dpkg-buildflags
double accepts only C<--get NAME> and returns C<MOCK_NAME>. Provider
fixtures supply synthetic architecture, package, ABI and pkg-config data.
Use C<MOCK_PC_ERROR_AFTER_OUTPUT> to simulate pkgconf printing a version
before reporting an error.
The dpkg double records the comparison arguments. Use C<MOCK_FAIL> for
a negative comparison. It never consults an installed package database.
Other doubles return success after recording. Missing log authority or
invalid queries fail before simulating success. Requires Perl core modules only.

=cut
