#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# OpenI2Pd: update packaging metadata.
#
# Synchronize packaging versions and source checksums with
# libi2pd/version.h after a published release. The default check mode is
# read-only; --write validates all required files before atomically
# replacing any of them. Historical release notes, readiness registers
# and Android/Debian release entries are deliberately not rewritten.
#

use 5.016;
use strict;
use warnings;

use Cwd            qw(abs_path);
use File::Basename qw(dirname);
use File::Spec;
use File::Temp   qw(tempfile);
use FindBin      qw($Bin);
use Getopt::Long qw(GetOptionsFromArray);

my $VERSION_PATTERN =
  qr/\A(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\z/x;
my $SHA256_PATTERN = qr/\A[0-9a-fA-F]{64}\z/x;
my $WEEKDAY        = qr/Mon|Tue|Wed|Thu|Fri|Sat|Sun/x;
my $MONTH          = qr/Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec/x;
my $DAY            = qr/0[1-9]|[12][0-9]|3[01]/x;
my $DATE_PATTERN   = qr/($WEEKDAY)[ ]($MONTH)[ ]($DAY)[ ]([0-9]{4})/x;
my $DEBIAN_DATE    = qr/($WEEKDAY),[ ]([0-9]{1,2})[ ]($MONTH)[ ]([0-9]{4})/x;
my $DEBIAN_TIME    = qr/[0-9]{2}:[0-9]{2}:[0-9]{2}[ ][+-][0-9]{4}/x;

my $PRODUCT_VERSION_HEADER = 'libi2pd/version.h';
my $RPM_STABLE             = 'contrib/rpm/i2pd.spec';
my $RPM_GIT                = 'contrib/rpm/i2pd-git.spec';
my $RPM_SOURCE_SHA         = 'contrib/rpm/source.sha256';
my $FORMULA                = 'contrib/homebrew/Formula/openi2pd.rb';
my $OPENBSD_MAKEFILE       = 'contrib/openbsd/port/Makefile';
my $STATIC_SPEC            = 'contrib/static/i2pd.spec';
my $I2PDCTL                = 'tools/scripts/i2pdctl';
my $DEBIAN_CHANGELOG       = 'debian/changelog';
my $ANDROID_BUILD_GRADLE   = 'android/app/build.gradle';
my @MAN_PAGES              =
  qw(i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools);
my @PKGBUILD_ROOTS         = qw(contrib/arch contrib/artix);
my $PKGREL_PATTERN         = qr/\A[1-9][0-9]*(?:\.[1-9][0-9]*)?\z/x;
my $DOTTED_VERSION         = qr/[0-9]+\.[0-9]+\.[0-9]+/x;
my $SOURCE_NAME            = qr/openi2pd-$DOTTED_VERSION-source\.tar\.gz/x;
my $STABLE_SOURCE_NAME_RE  = qr/\A$SOURCE_NAME\z/x;
my $REPOSITORY             = 'https://github.com/daviduhden/openi2pd';
my $GIT_SUFFIX             = qr/(?:\.git)?(?:\#[A-Za-z0-9._=\/-]+)?/x;
my $GIT_SOURCE_RE = qr{\A(?:[^: \t]+::)?git\+\Q$REPOSITORY\E$GIT_SUFFIX\z}x;
my @WEEKDAY_NAMES = qw(Sun Mon Tue Wed Thu Fri Sat);
my @MONTH_NAMES   = qw(Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec);

my $root;

sub usage_text {
    return <<'USAGE';
usage: update-packaging-metadata.pl [--check|--write] [options]

Check or synchronize OpenI2Pd packaging metadata from libi2pd/version.h.
The default mode is --check and never modifies files.

options:
  --check                   Read-only consistency check (default)
  --write                   Atomically update packaging metadata files
  --version X.Y.Z           Target version; required for --write, and
                            checked against version.h in --check
  --source-sha256 HEX       Published source archive SHA-256; required
                            for --write and exactly 64 hexadecimal digits
  --tree ROOT               Repository root (default: this checkout)
  --tap-formula PATH        Also check or update a Homebrew tap formula
  --changelog-date DATE     RPM changelog date as "Day Mon DD YYYY"
                            (default: SOURCE_DATE_EPOCH in UTC when set,
                            else the top debian/changelog UTC date, else
                            Thu Jan 01 1970; the weekday and calendar day
                            are validated)
  --help                    Show this help on stdout and exit 0

Updated by --write:
  libi2pd/version.h (MAJOR/MINOR/MICRO only; product patch untouched)
  contrib/rpm/i2pd.spec and contrib/rpm/i2pd-git.spec
  contrib/rpm/source.sha256
  contrib/homebrew/Formula/openi2pd.rb (and --tap-formula, if supplied)
  contrib/openbsd/port/Makefile
  contrib/arch/**/PKGBUILD and paired .SRCINFO
  contrib/artix/**/PKGBUILD and paired .SRCINFO
  man/i2pd.1, man/i2pd-tui.1, man/i2pd-mail.1, man/i2pd-irc.1,
  man/i2pdctl.1 and man/openi2pd-tools.1
  tools/scripts/i2pdctl

Checked but never rewritten:
  contrib/static/i2pd.spec, debian/changelog and Android versionName/
  versionCode when android/app/build.gradle exists. Historical release
  notes, readiness registers, Debian changelog entries and release assets
  are never modified.

Exit status: 0 success; 1 metadata mismatch or file failure; 2 invalid usage.
USAGE
}

sub usage_error {
    my ($message) = @_;
    print STDERR "update-packaging-metadata: $message\n";
    exit 2;
}

sub problem_text {
    my ($message) = @_;
    print STDERR "update-packaging-metadata: $message\n";
    return;
}

sub tree_path {
    my ($relative) = @_;
    return File::Spec->catfile( $root, split m{/}x, $relative );
}

sub read_raw {
    my ($path) = @_;
    if ( !-e $path ) {
        return ( undef, 'file is missing' );
    }
    if ( !-f $path ) {
        return ( undef, 'not a regular file' );
    }
    open my $handle, '<:raw', $path or return ( undef, "cannot read: $!" );
    local $/ = undef;
    my $content = <$handle>;
    close $handle or return ( undef, "cannot close: $!" );
    return ( defined $content ? $content : '', undef );
}

sub write_atomic {
    my ( $path, $contents ) = @_;
    my $directory = dirname($path);
    my $mode      = oct('0644');
    if ( -e $path ) {
        my @info = stat $path;
        die "cannot stat $path: $!\n"                      unless @info;
        die "refusing to replace non-regular file $path\n" unless -f $path;
        $mode = $info[2] & oct('07777');
    }
    my ( $handle, $temporary ) =
      tempfile( '.openi2pd-metadata-XXXXXX', DIR => $directory, UNLINK => 0 );
    if ( !binmode $handle ) {
        close $handle;
        unlink $temporary;
        die "cannot switch $path to binary mode\n";
    }
    if ( !print {$handle} $contents ) {
        my $error = $!;
        close $handle;
        unlink $temporary;
        die "cannot write $path: $error\n";
    }
    if ( !close $handle ) {
        my $error = $!;
        unlink $temporary;
        die "cannot close temporary file for $path: $error\n";
    }
    if ( !chmod $mode, $temporary ) {
        my $error = $!;
        unlink $temporary;
        die "cannot set permissions on temporary file for $path: $error\n";
    }
    if ( !rename $temporary, $path ) {
        my $error = $!;
        unlink $temporary;
        die "cannot replace $path: $error\n";
    }
    return;
}

sub count_matches {
    my ( $text, $regex ) = @_;
    my $count = 0;
    while ( $text =~ /$regex/xmg ) {
        ++$count;
    }
    return $count;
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

sub civil_from_days {
    my ($days) = @_;
    my $z      = $days + 719468;
    my $era    = int( $z / 146097 );
    $era -= 1 if $z < 0 && $z % 146097 != 0;
    my $doe = $z - $era * 146097;
    my $yoe = int(
        (
            $doe -
              int( $doe / 1460 ) +
              int( $doe / 36524 ) -
              int( $doe / 146096 )
        ) / 365
    );
    my $year = $yoe + $era * 400;
    my $doy =
      $doe - ( 365 * $yoe + int( $yoe / 4 ) - int( $yoe / 100 ) );
    my $mp    = int( ( 5 * $doy + 2 ) / 153 );
    my $day   = $doy - int( ( 153 * $mp + 2 ) / 5 ) + 1;
    my $month = $mp + ( $mp < 10 ? 3 : -9 );
    $year += 1 if $month <= 2;
    return ( $year, $month, $day );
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
    my $month_index = month_index($month);
    return ( 0, 'month name is not recognized' )
      if $month_index < 0;
    return ( 0, 'year is out of range' )
      if $year < 1 || $year > 9999;
    return ( 0, 'month is out of range' )
      if $month_index < 0 || $month_index > 11;
    my $limit = days_in_month( $year, $month_index + 1 );
    return ( 0, 'day is out of range for the month' )
      if $day < 1 || $day > $limit;
    my $expected =
      $WEEKDAY_NAMES[ weekday_index( $year, $month_index + 1, $day ) ];
    return ( 0, "weekday $weekday does not match $expected" )
      if $weekday ne $expected;
    return ( 1, undef );
}

sub validate_changelog_date {
    my ($date) = @_;
    return ( undef, 'date is missing' ) unless defined $date;
    my ( $weekday, $month, $day, $year ) = $date =~ /\A$DATE_PATTERN\z/x;
    return ( undef, 'expected "Day Mon DD YYYY"' ) unless defined $weekday;
    my ( $ok, $error ) =
      validate_calendar_parts( $weekday, $month, $day, $year + 0 );
    return ( undef,                        $error ) unless $ok;
    return ( "$weekday $month $day $year", undef );
}

sub date_from_epoch_utc {
    my ($epoch) = @_;
    return ( undef, 'SOURCE_DATE_EPOCH must be a non-negative integer' )
      if !defined $epoch || $epoch !~ /\A[0-9]+\z/x;
    return ( undef, 'SOURCE_DATE_EPOCH is out of range' )
      if length($epoch) > 12;
    my $seconds = $epoch + 0;
    return ( undef, 'SOURCE_DATE_EPOCH is out of range' )
      if $seconds > 253402300799;
    my $days = int( $seconds / 86400 );
    my ( $year, $month, $day ) = civil_from_days($days);
    return ( undef, 'SOURCE_DATE_EPOCH is out of range' )
      if $year < 1970 || $year > 9999;
    my $weekday    = $WEEKDAY_NAMES[ weekday_index( $year, $month, $day ) ];
    my $month_name = $MONTH_NAMES[ $month - 1 ];
    return ( sprintf( '%s %s %02d %04d', $weekday, $month_name, $day, $year ),
        undef );
}

sub parse_debian_changelog_top_date {
    my ($text) = @_;
    return unless defined $text;
    return unless $text =~ /\A[^\n]*\n.*?^[ ]--[ ][^\n]*?[ ][ ]([^\n]+)$/xms;
    my $date = $1;
    my ( $weekday, $day, $month, $year ) = $date =~ /\A$DEBIAN_DATE/x;
    return unless defined $weekday;
    my ( $ok, $error ) =
      validate_calendar_parts( $weekday, $month, $day + 0, $year + 0 );
    return unless $ok;
    return sprintf( '%s %s %02d %04d', $weekday, $month, $day, $year );
}

sub parse_rpm_top_date {
    my ($text) = @_;
    return unless defined $text;
    return unless $text =~ /^\*[ \t]+([^\n]+)$/xm;
    my $line = $1;
    if ( $line =~ /\A($DATE_PATTERN)[ ]/x ) {
        my ( $normalized, $error ) = validate_changelog_date($1);
        return $normalized if defined $normalized;
    }
    return;
}

sub resolve_repository_date {
    my ( $relative, $fallback ) = @_;
    my ( $text,     $error )    = read_raw( tree_path($relative) );
    return $fallback if defined $error || !defined $text;
    my $value =
      $relative eq $DEBIAN_CHANGELOG
      ? parse_debian_changelog_top_date($text)
      : parse_rpm_top_date($text);
    return defined $value ? $value : $fallback;
}

sub collect_pkgbuild_paths {
    my ( $directory, $relative, $output ) = @_;
    return if !-d $directory || -l $directory;
    opendir my $handle, $directory or return;
    my @entries = sort grep { $_ ne '.' && $_ ne '..' } readdir $handle;
    closedir $handle;
    for my $entry (@entries) {
        my $path           = File::Spec->catfile( $directory, $entry );
        my $child_relative = length $relative ? "$relative/$entry" : $entry;
        next if -l $path;
        if ( -d $path ) {
            collect_pkgbuild_paths( $path, $child_relative, $output );
        }
        elsif ( -f $path && $entry =~ /\APKGBUILD(?:[.-][A-Za-z0-9._-]+)?\z/x )
        {
            push @{$output}, $child_relative;
        }
    }
    return;
}

sub discover_pkgbuilds {
    my @found;
    for my $relative_root (@PKGBUILD_ROOTS) {
        my $path = tree_path($relative_root);
        next if !-d $path || -l $path;
        collect_pkgbuild_paths( $path, $relative_root, \@found );
    }
    my @ordered = sort @found;
    return @ordered;
}

sub srcinfo_candidates_for {
    my ($relative) = @_;
    my ( $directory, $base ) =
      $relative =~ m{\A(.*)/([^/]+)\z}x ? ( $1, $2 ) : ( '', $relative );
    my @names;
    if ( $base eq 'PKGBUILD' ) {
        @names = ('.SRCINFO');
    }
    else {
        my $suffix = $base;
        $suffix =~ s/\APKGBUILD[.-]//x;
        @names = ( ".SRCINFO.$suffix", ".SRCINFO-$suffix", '.SRCINFO' );
    }
    return map { length $directory ? "$directory/$_" : $_ } @names;
}

sub shell_strip_comment {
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

sub shell_brace_delta {
    my ($line) = @_;
    my $clean  = shell_strip_comment($line);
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
    my $index     = $start;
    my $value     = '';
    my $quote     = '';
    my $raw_start = $start;
    my $started   = 0;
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
    my $raw = substr( $string, $raw_start, $index - $raw_start );
    return {
        value     => $value,
        raw       => $raw,
        raw_start => $raw_start,
        raw_end   => $index,
        quote     => token_quote_character($raw),
        started   => $started,
    };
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
        my $word = parse_shell_word_at( $inner, $index );
        $index = $word->{raw_end};
        $word->{raw_start} += $base_offset;
        $word->{raw_end}   += $base_offset;
        delete $word->{started};
        push @elements, $word;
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

sub pkgbuild_lines {
    my ($text) = @_;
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
    return ( \@line_starts, \@line_texts );
}

sub scan_pkgbuild {
    my ( $text, $allow_functions ) = @_;
    $allow_functions //= 1;
    my ( $starts, $lines ) = pkgbuild_lines($text);
    my $function_name = qr/[A-Za-z_][A-Za-z0-9_-]*/x;
    my $signature     = qr/\A\s*(?:function\s+)?($function_name)\s*\(\s*\)\s*/x;
    my @assignments;
    my @functions;
    my @errors;
    my $line_count = scalar @{$lines};
    my $line_index = 0;

    while ( $line_index < $line_count ) {
        my $line       = $lines->[$line_index];
        my $line_start = $starts->[$line_index];
        my $clean      = shell_strip_comment($line);
        if (   $allow_functions
            && $clean =~ /$signature\{/x )
        {
            my $name       = $1;
            my $depth      = shell_brace_delta($line);
            my $body_start = $line_index;
            my $next_line  = $line_index + 1;
            while ( $depth > 0 && $next_line < $line_count ) {
                $depth += shell_brace_delta( $lines->[$next_line] );
                ++$next_line;
            }
            push @functions,
              {
                name => $name,
                line => $body_start + 1,
                body => join "\n",
                @{$lines}[ $body_start .. $next_line - 1 ],
              };
            $line_index = $next_line;
            next;
        }
        if (   $allow_functions
            && $clean =~ /$signature\z/x )
        {
            my $name      = $1;
            my $next_line = $line_index + 1;
            while ($next_line < $line_count
                && $lines->[$next_line] =~ /\A\s*\z/x )
            {
                ++$next_line;
            }
            if ( $next_line < $line_count
                && shell_strip_comment( $lines->[$next_line] ) =~ /\A\s*\{/x )
            {
                my $depth  = shell_brace_delta( $lines->[$next_line] );
                my $cursor = $next_line + 1;
                while ( $depth > 0 && $cursor < $line_count ) {
                    $depth += shell_brace_delta( $lines->[$cursor] );
                    ++$cursor;
                }
                push @functions,
                  {
                    name => $name,
                    line => $line_index + 1,
                    body => join "\n",
                    @{$lines}[ $line_index .. $cursor - 1 ],
                  };
                $line_index = $cursor;
                next;
            }
        }
        if ( $clean =~ /\A\s*([A-Za-z_][A-Za-z0-9_]*)=(.*)\z/sx ) {
            my ( $name, $rest ) = ( $1, $2 );
            my $equals       = index( $line, '=' );
            my $after_equals = $line_start + $equals + 1;
            my $tail         = substr( $text, $after_equals );
            if ( $tail =~ /\A[ \t]*(?:\r?\n[ \t]*)?\(/x ) {
                my $open           = index( $text, '(', $after_equals );
                my $closing_offset = find_array_close( $text, $open );
                if ( !defined $closing_offset ) {
                    push @errors,
                        "line "
                      . ( $line_index + 1 )
                      . ": unterminated array assignment to $name";
                    $line_index = $line_count;
                    next;
                }
                my $inner_start = $open + 1;
                my $inner =
                  substr( $text, $inner_start, $closing_offset - $inner_start );
                my $elements = parse_shell_array_inner( $inner, $inner_start );
                push @assignments,
                  {
                    name     => $name,
                    kind     => 'array',
                    line     => $line_index + 1,
                    start    => $line_start,
                    end      => $closing_offset + 1,
                    elements => $elements,
                  };
                my $consumed = substr( $text, $line_start,
                    $closing_offset + 1 - $line_start );
                my $newlines = () = $consumed =~ /\n/xg;
                $line_index = $line_index + $newlines + 1;
                next;
            }
            my $word     = parse_shell_word_at( $text, $after_equals );
            my $end      = $word->{raw_end};
            my $consumed = substr( $text, $line_start, $end - $line_start );
            my $newlines = () = $consumed =~ /\n/xg;
            push @assignments,
              {
                name      => $name,
                kind      => 'scalar',
                line      => $line_index + 1,
                start     => $line_start,
                end       => $end,
                raw_start => $word->{raw_start},
                raw_end   => $word->{raw_end},
                raw       => $word->{raw},
                value     => $word->{value},
                quote     => $word->{quote},
                started   => $word->{started},
              };
            $line_index = $line_index + $newlines + 1;
            next;
        }
        ++$line_index;
    }
    return {
        text        => $text,
        assignments => \@assignments,
        functions   => \@functions,
        errors      => \@errors,
    };
}

sub assignments_named {
    my ( $scan, $name ) = @_;
    return grep { $_->{name} eq $name } @{ $scan->{assignments} };
}

sub scalar_assignment_value {
    my ( $scan, $name ) = @_;
    my @matches = assignments_named( $scan, $name );
    return ( undef, "missing or duplicate $name" ) if @matches != 1;
    my $entry = $matches[0];
    return ( undef, "$name is not a scalar assignment" )
      if $entry->{kind} ne 'scalar';
    return ( $entry->{value}, undef );
}

sub array_assignment_values {
    my ( $scan, $name ) = @_;
    my @matches = assignments_named( $scan, $name );
    return ( undef, "missing or duplicate $name" ) if @matches != 1;
    my $entry = $matches[0];
    return ( undef, "$name is not an array assignment" )
      if $entry->{kind} ne 'array';
    return ( [ map { $_->{value} } @{ $entry->{elements} } ], undef, $entry, );
}

sub expand_pkgbuild_value {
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

my %VERSION_METADATA_FIELD = map { $_ => 1 } qw(
  depends optdepends makedepends checkdepends provides conflicts replaces
  backup license groups pkgdesc url
);

sub contains_version_variable {
    my ($value) = @_;
    my $field = qr/pkgver|pkgrel/x;
    return defined $value
      && $value =~ /\$(?:\{$field\}|$field(?![A-Za-z0-9_]))/x ? 1 : 0;
}

sub extract_version_fields {
    my ( $scan, $version, $pkgrel, $package_names, $pkgbase ) = @_;
    my %fields;
    my $record_assignment = sub {
        my ( $block, $entry, $pkgname_for_vars ) = @_;
        my $field = $entry->{name};
        return unless $VERSION_METADATA_FIELD{$field};
        my @raw_values =
          $entry->{kind} eq 'array'
          ? map { $_->{value} } @{ $entry->{elements} }
          : ( $entry->{value} );
        return unless grep { contains_version_variable($_) } @raw_values;
        my %variables = (
            pkgver  => $version,
            pkgrel  => $pkgrel           // '',
            pkgbase => $pkgbase          // '',
            pkgname => $pkgname_for_vars // ( $package_names->[0] // '' ),
        );
        my @expanded =
          map { expand_pkgbuild_value( $_, \%variables ) } @raw_values;
        push @{ $fields{$block}{$field} }, @expanded;
    };
    for my $entry ( @{ $scan->{assignments} } ) {
        $record_assignment->( 'base', $entry, $package_names->[0] );
    }
    for my $function ( @{ $scan->{functions} } ) {
        my $name = $function->{name} // '';
        my $block;
        my $pkgname_for_vars;
        if ( $name eq 'package' ) {
            next unless @{$package_names};
            $pkgname_for_vars = $package_names->[0];
            $block            = 'base';
        }
        elsif ( $name =~ /\Apackage_(.+)\z/x ) {
            my $pkgname = $1;
            next unless grep { $_ eq $pkgname } @{$package_names};
            $pkgname_for_vars = $pkgname;
            $block            = "pkgname:$pkgname";
        }
        else {
            next;
        }
        my $body_scan = scan_pkgbuild( $function->{body} // '', 0 );
        for my $entry ( @{ $body_scan->{assignments} } ) {
            $record_assignment->( $block, $entry, $pkgname_for_vars );
        }
    }
    return \%fields;
}

sub split_source_specification {
    my ($entry) = @_;
    my ( $name, $url );
    if ( $entry =~ /\A([^:]+)::(.+)\z/sx ) {
        ( $name, $url ) = ( $1, $2 );
    }
    else {
        $url  = $entry;
        $name = $url;
        $name =~ s{[?#].*\z}{}x;
        $name =~ s{\A.*/}{}x;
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
    return 1
      if $url =~
      m{\A\Q$REPOSITORY\E/releases/download/v$DOTTED_VERSION/$SOURCE_NAME\z}x;
    return 1 if defined $name && $name =~ $STABLE_SOURCE_NAME_RE;
    return 0;
}

sub expected_release_url {
    my ($version) = @_;
    return "https://github.com/daviduhden/openi2pd/releases/download/"
      . "v$version/openi2pd-$version-source.tar.gz";
}

sub pkgbuild_identity {
    my ( $label, $scan, $errors ) = @_;
    my @pkgname_matches = assignments_named( $scan, 'pkgname' );
    my @package_names;
    if ( @pkgname_matches != 1 ) {
        push @{$errors}, "$label: missing or duplicate pkgname";
    }
    else {
        my $entry = $pkgname_matches[0];
        if ( $entry->{kind} eq 'array' ) {
            @package_names = map { $_->{value} } @{ $entry->{elements} };
        }
        else {
            @package_names = ( $entry->{value} );
        }
        push @{$errors}, "$label: pkgname is empty" unless @package_names;
        push @{$errors}, "$label: pkgname contains an empty value"
          if grep { !length } @package_names;
    }
    my ($pkgbase) = scalar_assignment_value( $scan, 'pkgbase' );
    $pkgbase = $package_names[0] if !defined $pkgbase && @package_names;
    my $lower_identity =
      lc join( ' ', $label, @package_names, ( $pkgbase // '' ) );
    my $service = qr/init|openrc|runit|s6|dinit|service/x;
    my $init_like =
      $lower_identity =~ /(?<![A-Za-z])$service(?![A-Za-z])/x ? 1 : 0;
    my $git_like = $lower_identity =~ /(?:^|[\/\s-])git(?:$|[\/\s-])/x ? 1 : 0;
    return ( \@package_names, $pkgbase, $init_like, $git_like );
}

sub pkgbuild_sources {
    my ( $label, $scan, $variables, $errors ) = @_;
    my ( $source_values, $source_error, $source_entry ) =
      array_assignment_values( $scan, 'source' );
    push @{$errors}, "$label: $source_error" if defined $source_error;
    my ( $checksum_values, $checksum_error, $checksum_entry ) =
      array_assignment_values( $scan, 'sha256sums' );
    push @{$errors}, "$label: $checksum_error" if defined $checksum_error;

    my @expanded_sources;
    if ( defined $source_values ) {
        @expanded_sources =
          map { expand_pkgbuild_value( $_, $variables ) } @{$source_values};
    }
    if ( defined $source_values && defined $checksum_values ) {
        push @{$errors},
          "$label: source and sha256sums must have the same number of entries"
          if @{$source_values} != @{$checksum_values};
    }

    my @source_records;
    my $release_index;
    my @vcs_indices;
    if ( defined $source_values && defined $checksum_values ) {
        for my $index ( 0 .. $#expanded_sources ) {
            my $entry = $expanded_sources[$index];
            my ( $name, $url ) = split_source_specification($entry);
            my $checksum_value = $checksum_values->[$index];
            my $row            = {
                index        => $index,
                raw_value    => $source_values->[$index],
                expanded     => $entry,
                name         => $name,
                url          => $url,
                checksum     => $checksum_value,
                vcs          => is_vcs_source($url),
                release_like => is_release_source( $name, $url ),
            };
            push @source_records, $row;
            if ( $row->{vcs} ) {
                push @vcs_indices, $index;
            }
            if ( $row->{release_like} ) {
                if ( defined $release_index ) {
                    push @{$errors},
                      "$label: source declares more than one release archive";
                }
                else {
                    $release_index = $index;
                }
            }
        }
    }
    return (
        $source_values,  $source_entry,      $checksum_values,
        $checksum_entry, \@expanded_sources, \@source_records,
        $release_index,  \@vcs_indices
    );
}

sub check_git_sources {
    my ( $diagnostics, $source_values, $source_records, $vcs_indices ) = @_;
    my ( $label, $errors, $mismatches ) =
      @{$diagnostics}{qw(label errors mismatches)};
    if ( !defined $source_values ) {
        push @{$errors}, "$label: git recipe is missing source array";
    }
    elsif ( !@{$vcs_indices} ) {
        push @{$errors}, "$label: git recipe must declare a git+ VCS source";
    }
    for my $index ( 0 .. $#{$source_records} ) {
        my $row = $source_records->[$index];
        if ( $row->{vcs} ) {
            if ( !defined $row->{url} || $row->{expanded} !~ $GIT_SOURCE_RE ) {
                push @{$mismatches},
                    "$label: VCS source is "
                  . $row->{expanded}
                  . ", expected "
                  . 'git+https://github.com/daviduhden/openi2pd.git';
            }
            if (  !defined $row->{checksum}
                || uc( $row->{checksum} ) ne 'SKIP' )
            {
                push @{$mismatches},
                  "$label: VCS source sha256sums entry is "
                  . (
                    defined $row->{checksum} ? $row->{checksum} : '(missing)' )
                  . ", expected SKIP";
            }
        }
        elsif ( $row->{release_like} ) {
            push @{$errors},
              "$label: git recipe must not use a release source archive";
        }
        else {
            if (   defined $row->{checksum}
                && $row->{checksum} !~ /\ASKIP\z/x
                && $row->{checksum} !~ $SHA256_PATTERN )
            {
                push @{$errors},
                  "$label: invalid sha256sums entry $row->{checksum}";
            }
        }
    }
    return;
}

sub check_stable_sources {
    my ( $diagnostics, $version, $checksum, $source_records, $release_index ) =
      @_;
    my ( $label, $errors, $mismatches ) =
      @{$diagnostics}{qw(label errors mismatches)};
    my $expected_url  = expected_release_url($version);
    my $expected_name = "openi2pd-$version-source.tar.gz";
    if ( !defined $release_index ) {
        push @{$mismatches}, "$label: missing release source $expected_name";
    }
    else {
        my $row = $source_records->[$release_index];
        if ( $row->{url} ne $expected_url ) {
            push @{$mismatches},
              "$label: source URL is $row->{url}, expected $expected_url";
        }
        if ( $row->{name} ne $expected_name ) {
            push @{$mismatches},
              "$label: source name is $row->{name}, expected $expected_name";
        }
        my $checksum_value = $row->{checksum};
        if ( !defined $checksum_value
            || $checksum_value =~ /\ASKIP\z/ix )
        {
            push @{$mismatches},
              "$label: stable release sha256sums must not be SKIP";
        }
        elsif ( lc($checksum_value) ne $checksum ) {
            push @{$mismatches},
"$label: stable release sha256 is $checksum_value, expected $checksum";
        }
    }
    check_extra_sources( $label, $source_records, $release_index, $errors );
    return;
}

sub check_extra_sources {
    my ( $label, $source_records, $release_index, $errors ) = @_;
    for my $row ( @{$source_records} ) {
        next if $row->{index} == ( $release_index // -1 );
        if ( $row->{vcs} ) {
            push @{$errors}, "$label: stable recipe must not use a VCS source";
            next;
        }
        if ( $row->{release_like} ) {
            next;
        }
        if ( defined $row->{url}
            && $row->{url} =~ m{\A(?:https?|ftp)://}x )
        {
            push @{$errors},
              "$label: stable recipe has unexpected remote source "
              . $row->{url};
            next;
        }
        if (   defined $row->{checksum}
            && $row->{checksum} !~ /\ASKIP\z/x
            && $row->{checksum} !~ $SHA256_PATTERN )
        {
            push @{$errors},
              "$label: invalid sha256sums entry $row->{checksum}";
        }
    }
    return;
}

sub check_pkgbuild_metadata {
    my ( $label, $scan, $errors ) = @_;
    my @function_names = map { $_->{name} } @{ $scan->{functions} };
    push @{$errors}, "$label: missing package() function"
      unless grep { /\Apackage(?:_|$)/x } @function_names;

    my @license_matches = assignments_named( $scan, 'license' );
    if ( @license_matches != 1 ) {
        push @{$errors}, "$label: missing or duplicate license assignment";
    }
    else {
        my $entry = $license_matches[0];
        my @licenses =
          $entry->{kind} eq 'array'
          ? map { $_->{value} } @{ $entry->{elements} }
          : ( $entry->{value} );
        push @{$errors}, "$label: license must include BSD-3-Clause"
          unless grep { $_ eq 'BSD-3-Clause' } @licenses;
    }
    return;
}

sub check_package_version {
    my ( $label, $scan, $version, $errors, $mismatches ) = @_;
    my ( $pkgver, $pkgver_error ) = scalar_assignment_value( $scan, 'pkgver' );
    if ( defined $pkgver_error ) {
        push @{$errors}, "$label: $pkgver_error";
    }
    elsif ( $pkgver !~ $VERSION_PATTERN ) {
        push @{$errors}, "$label: pkgver '$pkgver' is not X.Y.Z";
    }
    elsif ( $pkgver ne $version ) {
        push @{$mismatches}, "$label: pkgver is $pkgver, expected $version";
    }
    my ( $pkgrel, $pkgrel_error ) = scalar_assignment_value( $scan, 'pkgrel' );
    if ( defined $pkgrel_error ) {
        push @{$errors}, "$label: $pkgrel_error";
    }
    elsif ( $pkgrel !~ $PKGREL_PATTERN ) {
        push @{$errors},
"$label: pkgrel '$pkgrel' must be a positive integer or integer.integer";
    }
    return ( $pkgver, $pkgrel );
}

sub inspect_pkgbuild {
    my ( $label, $text, $version, $checksum ) = @_;
    my $scan   = scan_pkgbuild($text);
    my @errors = @{ $scan->{errors} };
    my @mismatches;
    my ( $pkgver, $pkgrel ) =
      check_package_version( $label, $scan, $version, \@errors, \@mismatches );
    my ( $package_names, $pkgbase, $init_like, $git_like ) =
      pkgbuild_identity( $label, $scan, \@errors );
    my %variables = (
        pkgver  => $pkgver             // $version,
        pkgrel  => $pkgrel             // '',
        pkgbase => $pkgbase            // '',
        pkgname => $package_names->[0] // '',
    );
    my (
        $source_values,  $source_entry,     $checksum_values,
        $checksum_entry, $expanded_sources, $source_records,
        $release_index,  $vcs_indices
    ) = pkgbuild_sources( $label, $scan, \%variables, \@errors );
    $git_like = 1 if @{$vcs_indices} && !defined $release_index;
    my $diagnostics = {
        label      => $label,
        errors     => \@errors,
        mismatches => \@mismatches,
    };

    if ($git_like) {
        check_git_sources( $diagnostics, $source_values, $source_records,
            $vcs_indices );
    }
    elsif ( $init_like && !defined $release_index ) {
        if ( defined $source_values ) {
            for my $row ( @{$source_records} ) {
                next if $row->{vcs};
                my $checksum_value = $row->{checksum};
                if (
                    !defined $checksum_value
                    || (   $checksum_value !~ /\ASKIP\z/x
                        && $checksum_value !~ $SHA256_PATTERN )
                  )
                {
                    push @errors,
                      "$label: invalid sha256sums entry for " . $row->{name};
                }
            }
        }
    }
    else {
        check_stable_sources( $diagnostics, $version, $checksum,
            $source_records, $release_index );
    }
    check_pkgbuild_metadata( $label, $scan, \@errors );
    my $version_fields =
      extract_version_fields( $scan, $version, $pkgrel, $package_names,
        $pkgbase );

    return {
        label           => $label,
        scan            => $scan,
        errors          => \@errors,
        mismatches      => \@mismatches,
        pkgver          => $pkgver,
        pkgrel          => $pkgrel,
        package_names   => $package_names,
        pkgbase         => $pkgbase,
        init_like       => $init_like,
        git_like        => $git_like,
        source_values   => $expanded_sources,
        source_entry    => $source_entry,
        checksum_values => $checksum_values,
        checksum_entry  => $checksum_entry,
        source_records  => $source_records,
        version_fields  => $version_fields,
        release_index   => $release_index,
        vcs_indices     => $vcs_indices,
    };
}

sub rewrite_release_versions {
    my ( $raw, $version ) = @_;
    $raw =~ s{
        releases/download/v$DOTTED_VERSION/$SOURCE_NAME
    }{releases/download/v$version/openi2pd-$version-source.tar.gz}gx;
    $raw =~ s{
        $SOURCE_NAME
    }{openi2pd-$version-source.tar.gz}gx;
    return $raw;
}

sub quoted_token {
    my ( $value, $quote ) = @_;
    return "'" . $value . "'" if defined $quote && $quote eq "'";
    return '"' . $value . '"' if defined $quote && $quote eq '"';
    return $value;
}

sub apply_text_edits {
    my ( $text, $edits ) = @_;
    my @ordered =
      sort { $b->{start} <=> $a->{start} } @{$edits};
    for my $edit (@ordered) {
        substr( $text, $edit->{start}, $edit->{end} - $edit->{start},
            $edit->{replacement} );
    }
    return $text;
}

sub transform_pkgbuild {
    my ( $label, $text, $version, $checksum ) = @_;
    my $analysis   = inspect_pkgbuild( $label, $text, $version, $checksum );
    my @errors     = @{ $analysis->{errors} };
    my @mismatches = @{ $analysis->{mismatches} };
    return ( $text, \@errors, \@mismatches ) if @errors;

    my @edits;
    my $scan = $analysis->{scan};
    my ($pkgver_entries) =
      grep { $_->{name} eq 'pkgver' } @{ $scan->{assignments} };
    if ( $analysis->{pkgver} ne $version && defined $pkgver_entries ) {
        push @edits,
          {
            start       => $pkgver_entries->{raw_start},
            end         => $pkgver_entries->{raw_end},
            replacement => quoted_token( $version, $pkgver_entries->{quote} ),
          };
    }

    my $source_entry   = $analysis->{source_entry};
    my $checksum_entry = $analysis->{checksum_entry};
    if ( defined $source_entry ) {
        my $elements = $source_entry->{elements};
        for my $row ( @{ $analysis->{source_records} } ) {
            my $index   = $row->{index};
            my $element = $elements->[$index];
            if (   $row->{release_like}
                && $row->{raw_value} =~
                /openi2pd-[0-9]+\.[0-9]+\.[0-9]+-source\.tar\.gz/x )
            {
                my $replacement =
                  rewrite_release_versions( $row->{raw_value}, $version );
                if ( $replacement ne $row->{raw_value} ) {
                    push @edits,
                      {
                        start       => $element->{raw_start},
                        end         => $element->{raw_end},
                        replacement =>
                          quoted_token( $replacement, $element->{quote} ),
                      };
                }
            }
        }
    }
    if ( defined $checksum_entry ) {
        my $elements = $checksum_entry->{elements};
        for my $row ( @{ $analysis->{source_records} } ) {
            my $index   = $row->{index};
            my $element = $elements->[$index];
            my $replacement;
            if ( $row->{vcs} ) {
                $replacement = 'SKIP';
            }
            elsif ( $row->{release_like} ) {
                $replacement = $checksum;
            }
            else {
                next;
            }
            if (  !defined $element->{value}
                || uc( $element->{value} ) ne uc($replacement) )
            {
                push @edits,
                  {
                    start       => $element->{raw_start},
                    end         => $element->{raw_end},
                    replacement =>
                      quoted_token( $replacement, $element->{quote} ),
                  };
            }
        }
    }
    my $updated = apply_text_edits( $text, \@edits );
    return ( $updated, \@errors, \@mismatches );
}

sub parse_srcinfo_records {
    my ($text) = @_;
    my @records;
    my $position = 0;
    my $length   = length $text;
    while ( $position < $length ) {
        my $newline = index( $text, "\n", $position );
        my $end     = $newline < 0 ? $length : $newline;
        my $line    = substr( $text, $position, $end - $position );
        my $eol     = $newline < 0 ? '' : "\n";
        my $line_no = scalar(@records) + 1;
        my $start   = $position;
        $position = $newline < 0 ? $length : $newline + 1;
        my ( $key, $prefix, $value, $suffix );

        if ( $line =~ /\A(\s*)([A-Za-z0-9_]+)\s*=\s*(.*?)(\s*)\z/x ) {
            ( $prefix, $key, $value, $suffix ) = ( "$1$2", $2, $3, $4 );
        }
        push @records,
          {
            line    => $line,
            eol     => $eol,
            line_no => $line_no,
            start   => $start,
            end     => $end,
            key     => $key,
            value   => $value,
          };
    }
    return \@records;
}

sub expand_srcinfo_text {
    my ($records) = @_;
    my @lines = map { $_->{line} } @{$records};
    return join "\n", @lines;
}

sub srcinfo_fields {
    my ( $diagnostics, $records, $version, $pkgrel_value ) = @_;
    my ( $label, $errors, $mismatches ) =
      @{$diagnostics}{qw(label errors mismatches)};
    my $block  = 'base';
    my @blocks = ($block);
    my @seen_pkgnames;
    my %fields;
    for my $row ( @{$records} ) {
        next unless defined $row->{key};
        my $key   = $row->{key};
        my $value = $row->{value};
        if ( $key eq 'pkgname' ) {
            push @seen_pkgnames, $value;
            $block = "pkgname:$value";
            push @blocks, $block;
            next;
        }
        push @{ $fields{$block}{$key} }, $row;
        if ( $key eq 'pkgver' ) {
            if ( $value ne $version ) {
                push @{$mismatches},
                  "$label:$row->{line_no}: pkgver is $value, expected $version";
            }
        }
        elsif ( $key eq 'pkgrel' ) {
            if ( $value !~ $PKGREL_PATTERN ) {
                push @{$errors},
                  "$label:$row->{line_no}: invalid pkgrel '$value'";
            }
            elsif ( defined $pkgrel_value && $value ne $pkgrel_value ) {
                push @{$mismatches},
"$label:$row->{line_no}: pkgrel is $value, expected $pkgrel_value";
            }
        }
    }
    return ( \%fields, \@blocks, \@seen_pkgnames );
}

sub check_srcinfo_identity {
    my ( $diagnostics, $analysis, $records, $fields, $names ) = @_;
    my ( $label, $errors, $mismatches ) =
      @{$diagnostics}{qw(label errors mismatches)};
    my @expected_pkgnames = @{ $analysis->{package_names} };
    my @seen_pkgnames     = @{$names};
    my $pkgbase_rows      = $fields->{base}{pkgbase} // [];
    my $pkgbase_value = @{$pkgbase_rows} ? $pkgbase_rows->[-1]{value} : undef;
    for my $key (qw(pkgver pkgrel)) {
        push @{$errors}, "$label: missing $key field"
          unless grep { defined $_->{key} && $_->{key} eq $key } @{$records};
    }
    if ( !defined $pkgbase_value ) {
        push @{$errors}, "$label: missing pkgbase field";
    }
    elsif ( defined $analysis->{pkgbase}
        && $pkgbase_value ne $analysis->{pkgbase}
        && !grep { $_ eq $pkgbase_value } @expected_pkgnames )
    {
        push @{$mismatches},
          "$label: pkgbase is $pkgbase_value, expected $analysis->{pkgbase}";
    }
    if (@seen_pkgnames) {
        my @expected_sorted = sort @expected_pkgnames;
        my @seen_sorted     = sort @seen_pkgnames;
        if ( join( "\0", @expected_sorted ) ne join( "\0", @seen_sorted ) ) {
            push @{$mismatches},
                "$label: pkgname list is "
              . join( ', ', @seen_pkgnames )
              . ", expected "
              . join( ', ', @expected_pkgnames );
        }
    }
    else {
        push @{$errors}, "$label: missing pkgname field";
    }
    return;
}

sub compare_srcinfo_sources {
    my ( $label, $sources, $analysis, $mismatches, $base ) = @_;
    my @expected_sources = @{ $analysis->{source_values} };
    if ( $base && @{$sources} != @expected_sources ) {
        push @{$mismatches},
            "$label: source list has "
          . scalar( @{$sources} )
          . " entries, expected "
          . scalar(@expected_sources);
        return;
    }
    for my $index ( 0 .. $#{$sources} ) {
        next if !$base && !defined $analysis->{source_records}[$index];
        my $actual   = $sources->[$index]->{value};
        my $expected = $expected_sources[$index];
        if ( $actual ne $expected ) {
            push @{$mismatches},
"$label:$sources->[$index]->{line_no}: source is $actual, expected $expected";
        }
    }
    return;
}

sub compare_srcinfo_checksums {
    my ( $label, $checksums, $analysis, $mismatches, $base ) = @_;
    my @expected_checksums = @{ $analysis->{checksum_values} // [] };
    if ( $base && @{$checksums} != @expected_checksums ) {
        push @{$mismatches},
            "$label: sha256sums list has "
          . scalar( @{$checksums} )
          . " entries, expected "
          . scalar(@expected_checksums);
        return;
    }
    for my $index ( 0 .. $#{$checksums} ) {
        my $row = $analysis->{source_records}[$index];
        next unless defined $row;
        my $checksum_actual = $checksums->[$index]->{value};
        if ( $row->{vcs} ) {
            if ( uc($checksum_actual) ne 'SKIP' ) {
                push @{$mismatches},
"$label:$checksums->[$index]->{line_no}: VCS sha256sums is $checksum_actual, expected SKIP";
            }
        }
        elsif ( $row->{release_like}
            && lc($checksum_actual) ne lc( $expected_checksums[$index] // '' ) )
        {
            push @{$mismatches},
"$label:$checksums->[$index]->{line_no}: sha256sums is $checksum_actual, expected "
              . ( $expected_checksums[$index] // '' );
        }
    }
    return;
}

sub srcinfo_replacements {
    my ( $label, $analysis, $fields, $errors, $mismatches ) = @_;
    my %field_replacements;
    my $version_fields = $analysis->{version_fields} // {};
    for my $block_name ( sort keys %{$version_fields} ) {
        for my $field ( sort keys %{ $version_fields->{$block_name} } ) {
            my @expected       = @{ $version_fields->{$block_name}{$field} };
            my $actual_records = $fields->{$block_name}{$field} // [];
            if ( @{$actual_records} != @expected ) {
                push @{$errors},
                    "$label: $block_name field $field has "
                  . scalar( @{$actual_records} )
                  . ' entries, expected '
                  . scalar(@expected);
                next;
            }
            for my $index ( 0 .. $#expected ) {
                my $row    = $actual_records->[$index];
                my $actual = $row->{value};
                if ( $actual ne $expected[$index] ) {
                    push @{$mismatches},
"$label:$row->{line_no}: $field is $actual, expected $expected[$index]";
                    $field_replacements{ $row->{line_no} } = $expected[$index];
                }
            }
        }
    }
    return \%field_replacements;
}

sub rewrite_srcinfo_values {
    my ( $records, $version, $field_replacements ) = @_;
    my @updated_lines;
    for my $row ( @{$records} ) {
        my $line = $row->{line};
        if ( defined $row->{key} ) {
            my $key = $row->{key};
            if ( $key eq 'pkgver' ) {
                $line =~ s/^(\s*pkgver\s*=\s*).*?(\s*)$/${1}${version}${2}/x;
            }
            elsif ( exists $field_replacements->{ $row->{line_no} } ) {
                my $new_value = $field_replacements->{ $row->{line_no} };
                $line =~
                  s/^(\s*\Q$key\E\s*=\s*).*?(\s*)$/${1}${new_value}${2}/x;
            }
            elsif ( $key eq 'source' ) {
                my $new_value =
                  rewrite_release_versions( $row->{value}, $version );
                if ( $new_value ne $row->{value} ) {
                    $line =~
                      s/^(\s*source\s*=\s*).*?(\s*)$/${1}${new_value}${2}/x;
                }
            }
        }
        push @updated_lines, $line . $row->{eol};
    }
    return join '', @updated_lines;
}

sub rewrite_srcinfo_checksums {
    my ( $updated, $analysis, $checksum ) = @_;

    # Re-parse the updated text to map source/checksum ordering, then
    # rewrite checksum lines in place.
    my $new_records = parse_srcinfo_records($updated);
    my @new_lines   = map { $_->{line} . $_->{eol} } @{$new_records};
    my @groups;
    my $current_records = [];
    my $current_name    = 'base';
    for my $row ( @{$new_records} ) {
        if ( defined $row->{key} && $row->{key} eq 'pkgname' ) {
            push @groups,
              { name => $current_name, records => $current_records };
            $current_name    = 'pkgname:' . $row->{value};
            $current_records = [];
            next;
        }
        push @{$current_records}, $row;
    }
    push @groups, { name => $current_name, records => $current_records };
    for my $group (@groups) {
        my $sources =
          [ grep { defined $_->{key} && $_->{key} eq 'source' }
              @{ $group->{records} } ];
        my $checksums =
          [ grep { defined $_->{key} && $_->{key} eq 'sha256sums' }
              @{ $group->{records} } ];
        next unless @{$sources} || @{$checksums};
        next unless @{$sources} == @{$checksums};
        for my $index ( 0 .. $#{$sources} ) {
            my $row = @{ $analysis->{source_records} }[$index];
            next unless defined $row;
            my $new_value;
            if ( $row->{vcs} ) {
                $new_value = 'SKIP';
            }
            elsif ( $row->{release_like} ) {
                $new_value = $checksum;
            }
            else {
                next;
            }
            my $checksum_line = $checksums->[$index];
            my $old           = $checksum_line->{value};
            next
              if ( $row->{vcs} && uc($old) eq uc($new_value) )
              || ( !$row->{vcs} && lc($old) eq lc($new_value) );
            my $line = $checksum_line->{line};
            $line =~ s/^(\s*sha256sums\s*=\s*).*?(\s*)$/${1}${new_value}${2}/x;
            $new_lines[ $checksum_line->{line_no} - 1 ] =
              $line . $checksum_line->{eol};
        }
    }
    return join '', @new_lines;
}

sub transform_srcinfo {
    my ( $label, $text, $version, $checksum, $analysis ) = @_;
    my @errors;
    my @mismatches;
    my $records     = parse_srcinfo_records($text);
    my $diagnostics = {
        label      => $label,
        errors     => \@errors,
        mismatches => \@mismatches,
    };
    my ( $fields, $blocks, $names ) =
      srcinfo_fields( $diagnostics, $records, $version, $analysis->{pkgrel} );
    check_srcinfo_identity( $diagnostics, $analysis, $records, $fields,
        $names );
    for my $name ( @{$blocks} ) {
        my $sources   = $fields->{$name}{source}     // [];
        my $checksums = $fields->{$name}{sha256sums} // [];
        if ( @{$sources} != @{$checksums} ) {
            push @errors,
              "$label: source and sha256sums line counts differ in $name";
            next;
        }
        next if $name ne 'base' && !@{$sources} && !@{$checksums};
        my $base = $name eq 'base';
        compare_srcinfo_sources( $label, $sources, $analysis, \@mismatches,
            $base );
        compare_srcinfo_checksums( $label, $checksums, $analysis, \@mismatches,
            $base );
    }
    my $replacements =
      srcinfo_replacements( $label, $analysis, $fields, \@errors,
        \@mismatches );
    return ( $text, \@errors, \@mismatches ) if @errors;
    my $updated = rewrite_srcinfo_values( $records, $version, $replacements );
    $updated = rewrite_srcinfo_checksums( $updated, $analysis, $checksum );
    return ( $updated, \@errors, \@mismatches );
}

sub check_debian_changelog {
    my ( $label, $text, $version ) = @_;
    my @mismatches;
    my ($first_line) = $text =~ /\A([^\n]*)/x;
    my $package_release = qr/i2pd[ ]\(\Q$version\E-([1-9][0-9]*)\)/x;
    if ( !defined $first_line
        || $first_line !~ /\A${package_release}[ ](\S+);[ ]urgency=(\S+)\z/x )
    {
        my $shown = defined $first_line ? $first_line : '(missing)';
        push @mismatches,
"$label: first entry is '$shown', expected i2pd ($version-<revision>) unstable; urgency=...";
    }
    else {
        my ( $revision, $distribution, $urgency ) = ( $1, $2, $3 );
        my %valid_urgency =
          map { $_ => 1 } qw(low medium high emergency critical);
        push @mismatches,
          "$label: first entry urgency '$urgency' is not a Debian urgency"
          unless $valid_urgency{ lc $urgency };
        push @mismatches,
          "$label: first entry distribution '$distribution' is UNRELEASED"
          if $distribution =~ /UNRELEASED/x;
    }
    if ( $text =~ /^[ ]--[ ](.+?)\s{2,}(.+)$/xm ) {
        my $date = $2;
        if ( $date !~ /\A${DEBIAN_DATE}[ ]$DEBIAN_TIME\z/x ) {
            push @mismatches, "$label: invalid first changelog date '$date'";
        }
        else {
            my ( $weekday, $day, $month, $year ) = ( $1, $2, $3, $4 );
            my ( $ok, $error ) =
              validate_calendar_parts( $weekday, $month, $day + 0, $year + 0 );
            push @mismatches, "$label: first changelog date is invalid: $error"
              unless $ok;
        }
    }
    my $entries  = () = $text =~ /^i2pd[ ]\(/xmg;
    my $trailers = () = $text =~ /^[ ]--[ ]/xmg;
    push @mismatches,
      "$label: parsing found $entries entries but $trailers signature lines"
      if $entries != $trailers || !$entries;
    return \@mismatches;
}

sub parse_product_version {
    my ($text) = @_;
    my @lines  = split /\n/x, $text, -1;
    my %value;
    for my $field (qw(MAJOR MINOR MICRO)) {
        my @rows = grep { /\A\#define[ ]I2PD_VERSION_\Q$field\E[ ]/x } @lines;
        if ( @rows != 1 ) {
            return ( undef, "missing or duplicate product $field declaration" );
        }
        my ($number) =
          $rows[0] =~
          /\A\#define[ ]I2PD_VERSION_\Q$field\E[ ](0|[1-9][0-9]*)\z/x;
        if ( !defined $number ) {
            return ( undef, "invalid product $field declaration" );
        }
        $value{$field} = $number;
    }
    return ( "$value{MAJOR}.$value{MINOR}.$value{MICRO}", undef );
}

sub update_version_header {
    my ( $text, $version ) = @_;
    my ( $major, $minor, $micro ) = split /\./x, $version, 3;
    my %replacement = (
        MAJOR => $major,
        MINOR => $minor,
        MICRO => $micro,
    );
    my @lines = split /\n/x, $text, -1;
    for my $line (@lines) {
        if ( $line =~ /\A\#define[ ]I2PD_VERSION_(MAJOR|MINOR|MICRO)[ ]/x ) {
            my $field = $1;
            $line = "#define I2PD_VERSION_$field $replacement{$field}";
        }
    }
    return join "\n", @lines;
}

sub expected_source_sha_content {
    my ( $version, $checksum ) = @_;
    return "$checksum  openi2pd-$version-source.tar.gz\n";
}

sub transform_rpm_spec {
    my ( $label, $text, $version, $date, $is_git ) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;

    my $version_regex = qr/^Version:[ \t]*(\S+)[ \t]*$/xm;
    my $version_count = count_matches( $updated, $version_regex );
    if ( $version_count != 1 ) {
        push @errors, "$label: missing or duplicate Version line";
    }
    else {
        my ($old_version) = $updated =~ $version_regex;
        push @mismatches, "$label: Version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~ s/^(Version:[ \t]*)\S+([ \t]*)$/${1}${version}${2}/xm;
    }

    my $source_expected =
      $is_git
      ? 'https://github.com/daviduhden/openi2pd/archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz'
      : 'https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz';
    my $source_regex = qr/^Source0:[ \t]*(\S+)[ \t]*$/xm;
    my $source_count = count_matches( $updated, $source_regex );
    if ( $source_count != 1 ) {
        push @errors, "$label: missing or duplicate Source0 line";
    }
    else {
        my ($old_source) = $updated =~ $source_regex;
        push @mismatches,
          "$label: Source0 is $old_source, expected $source_expected"
          if $old_source ne $source_expected;
        $updated =~
          s/^(Source0:[ \t]*)\S+([ \t]*)$/${1}${source_expected}${2}/xm;
    }

    my $changelog_regex = qr/^%changelog[ \t]*$/xm;
    my $changelog_count = count_matches( $updated, $changelog_regex );
    if ( $changelog_count != 1 ) {
        push @errors, "$label: missing or duplicate %changelog section";
        return ( $updated, \@errors, \@mismatches );
    }

    my ( $head, $tail ) = $updated =~ /\A(.*?^%changelog[ \t]*\n)(.*)\z/xms;
    if ( !defined $head ) {
        push @errors, "$label: malformed %changelog section";
        return ( $updated, \@errors, \@mismatches );
    }

    my $top_line;
    if ( $tail =~ /\A(?:[ \t]*\n)*(\*[^\n]*)$/xm ) {
        $top_line = $1;
    }
    my $top_version;
    if ( defined $top_line && $top_line =~ /[ \t]-[ \t]*(\S+)[ \t]*\z/x ) {
        $top_version = $1;
    }
    my $expected_release = "$version-1";
    if ( !defined $top_version || $top_version ne $expected_release ) {
        push @mismatches,
            "$label: top changelog entry is "
          . ( defined $top_version ? $top_version : 'missing' )
          . ", expected $expected_release";
        my $entry =
            "* $date openi2pd maintainers "
          . "<daviduhden\@users.noreply.github.com> - $expected_release\n"
          . "- Release $version.\n\n";
        $updated = $head . $entry . $tail;
    }

    return ( $updated, \@errors, \@mismatches );
}

sub transform_formula {
    my ( $label, $text, $version, $checksum ) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $expected_url =
        'https://github.com/daviduhden/openi2pd/releases/download/'
      . "v$version/openi2pd-$version-source.tar.gz";

    my $url_regex       = qr/^([ \t]*url[ \t]+)"([^"]+)"([ \t]*)$/xm;
    my $url_value_regex = qr/^[ \t]*url[ \t]+"([^"]+)"[ \t]*$/xm;
    my $url_count       = count_matches( $updated, $url_regex );
    if ( $url_count != 1 ) {
        push @errors, "$label: missing or duplicate url line";
    }
    else {
        my ($old_url) = $updated =~ $url_value_regex;
        push @mismatches, "$label: url is $old_url, expected $expected_url"
          if $old_url ne $expected_url;
        my $quoted = '"' . $expected_url . '"';
        $updated =~ s/^([ \t]*url[ \t]+)"[^"]+"([ \t]*)$/${1}${quoted}${2}/xm;
    }

    my $sha_regex = qr/^([ \t]*sha256[ \t]+)"([0-9a-fA-F]{64})"([ \t]*)$/xm;
    my $sha_value_regex = qr/^[ \t]*sha256[ \t]+"([0-9a-fA-F]{64})"[ \t]*$/xm;
    my $sha_count       = count_matches( $updated, $sha_regex );
    if ( $sha_count != 1 ) {
        push @errors, "$label: missing or duplicate sha256 line";
    }
    else {
        my ($old_sha) = $updated =~ $sha_value_regex;
        push @mismatches, "$label: sha256 is $old_sha, expected $checksum"
          if lc($old_sha) ne $checksum;
        my $quoted = '"' . $checksum . '"';
        $updated =~
s/^([ \t]*sha256[ \t]+)"[0-9a-fA-F]{64}"([ \t]*)$/${1}${quoted}${2}/xm;
    }

    my $version_regex = qr/^[ \t]*version[ \t]+"([^"]+)"[ \t]*$/xm;
    my $version_count = count_matches( $updated, $version_regex );
    if ( $version_count > 1 ) {
        push @errors, "$label: duplicate version line";
    }
    elsif ( $version_count == 1 ) {
        my ($old_version) = $updated =~ $version_regex;
        push @mismatches, "$label: version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
          s/^([ \t]*version[ \t]+)"[^"]+"([ \t]*)$/${1}"${version}"${2}/xm;
    }

    return ( $updated, \@errors, \@mismatches );
}

sub transform_source_sha {
    my ( $label, $text, $version, $checksum ) = @_;
    my @errors;
    my @mismatches;
    my $expected = expected_source_sha_content( $version, $checksum );
    if ( !defined $text ) {
        push @mismatches, "$label: source checksum file is missing";
        return ( $expected, \@errors, \@mismatches );
    }
    my $expected_name = "openi2pd-$version-source.tar.gz";
    if ( $text =~ /\A([0-9a-fA-F]{64})[ ][ ]([^\n]+)\n?\z/x ) {
        my ( $old_checksum, $old_name ) = ( $1, $2 );
        push @mismatches,
          "$label: archive is $old_name, expected $expected_name"
          if $old_name ne $expected_name;
        push @mismatches, "$label: sha256 is $old_checksum, expected $checksum"
          if lc($old_checksum) ne $checksum;
    }
    else {
        push @mismatches,
          "$label: malformed source checksum content; expected "
          . "$expected_name with sha256 $checksum";
    }
    return ( $expected, \@errors, \@mismatches );
}

sub transform_openbsd_makefile {
    my ( $label, $text, $version ) = @_;
    my @errors;
    my @mismatches;
    my $updated  = $text;
    my $expected = "v$version";
    my $regex    = qr/^GH_TAGNAME[ \t]*=[ \t]*(\S+)[ \t]*$/xm;
    my $count    = count_matches( $updated, $regex );
    if ( $count != 1 ) {
        push @errors, "$label: missing or duplicate GH_TAGNAME line";
    }
    else {
        my ($old_tag) = $updated =~ $regex;
        push @mismatches, "$label: GH_TAGNAME is $old_tag, expected $expected"
          if $old_tag ne $expected;
        $updated =~
          s/^(GH_TAGNAME[ \t]*=[ \t]*)\S+([ \t]*)$/${1}${expected}${2}/xm;
    }
    return ( $updated, \@errors, \@mismatches );
}

sub transform_man_page {
    my ( $label, $text, $version ) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $regex   = qr/^\.Os[ \t]+OpenI2Pd[ \t]+(\S+)[ \t]*$/xm;
    my $count   = count_matches( $updated, $regex );
    if ( $count != 1 ) {
        push @errors, "$label: missing or duplicate .Os OpenI2Pd line";
    }
    else {
        my ($old_version) = $updated =~ $regex;
        push @mismatches,
          "$label: .Os OpenI2Pd version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
          s/^(\.Os[ \t]+OpenI2Pd[ \t]+)\S+([ \t]*)$/${1}${version}${2}/xm;
    }
    return ( $updated, \@errors, \@mismatches );
}

sub transform_i2pdctl {
    my ( $label, $text, $version ) = @_;
    my @errors;
    my @mismatches;
    my $updated     = $text;
    my $regex       = qr/^(my[ ]\$VERSION[ ]=[ ]')([^']+)(';)[ \t]*$/xm;
    my $value_regex = qr/^my[ ]\$VERSION[ ]=[ ]'([^']+)';[ \t]*$/xm;
    my $count       = count_matches( $updated, $regex );
    if ( $count != 1 ) {
        push @errors, "$label: missing or duplicate my \$VERSION line";
    }
    else {
        my ($old_version) = $updated =~ $value_regex;
        push @mismatches,
          "$label: my \$VERSION is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
s/^(my[ ]\$VERSION[ ]=[ ]')[^']+(';)([ \t]*)$/${1}${version}${2}${3}/xm;
    }
    return ( $updated, \@errors, \@mismatches );
}

sub check_static_spec {
    my ( $label, $text ) = @_;
    my @mismatches;
    my $count = count_matches( $text, qr/^Version:[ \t]*%\{ver\}[ \t]*$/xm );
    if ( $count != 1 ) {
        push @mismatches, "$label: Version must remain %{ver}";
    }
    return \@mismatches;
}

sub check_android_versions {
    my ( $label, $text, $version ) = @_;
    my @mismatches;
    my $name_regex = qr/^[ \t]*versionName[ \t]+"([^"]+)"[ \t]*$/xm;
    my $name_count = count_matches( $text, $name_regex );
    if ( $name_count != 1 ) {
        push @mismatches, "$label: missing or duplicate versionName";
    }
    else {
        my ($old_name) = $text =~ $name_regex;
        push @mismatches, "$label: versionName is $old_name, expected $version"
          if $old_name ne $version;
    }

    my ( $major, $minor, $micro ) = split /\./x, $version, 3;
    my $base   = $major * 1_000_000 + $minor * 10_000 + $micro * 100;
    my @fields = (
        [ 'versionCode', qr/^[ \t]*versionCode[ \t]+([0-9]+)[ \t]*$/xm ],
        [
            'i2pdBaseVersionCode',
            qr/^[ \t]*def[ ]i2pdBaseVersionCode[ \t]*=[ \t]*([0-9]+)[ \t]*$/xm
        ],
    );
    for my $field (@fields) {
        my ( $name, $regex ) = @{$field};
        my $count = count_matches( $text, $regex );
        if ( $count != 1 ) {
            push @mismatches, "$label: missing or duplicate $name";
        }
        else {
            my ($old_value) = $text =~ $regex;
            push @mismatches, "$label: $name is $old_value, expected $base"
              if $old_value ne "$base";
        }
    }
    return \@mismatches;
}

sub queue_write {
    my ( $pending, $seen, $entry ) = @_;
    my $key = abs_path( $entry->{path} );
    $key = File::Spec->rel2abs( $entry->{path} ) unless defined $key;
    return if $seen->{$key};
    $seen->{$key} = 1;
    push @{$pending}, $entry;
    return;
}

my $default_root = File::Spec->rel2abs(
    File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir ) );
my ( $check_flag, $write_flag, $help_flag );
my ( $version_arg, $checksum_arg, $tree_arg, $tap_arg, $date_arg );

sub parse_options {
    Getopt::Long::Configure(qw(no_auto_abbrev no_ignore_case));
    my $options_ok = GetOptionsFromArray(
        \@ARGV,
        'check'            => \$check_flag,
        'write'            => \$write_flag,
        'version=s'        => \$version_arg,
        'source-sha256=s'  => \$checksum_arg,
        'tree=s'           => \$tree_arg,
        'tap-formula=s'    => \$tap_arg,
        'changelog-date=s' => \$date_arg,
        'help'             => \$help_flag,
    );
    if ( !$options_ok || @ARGV ) {
        usage_error('invalid arguments; use --help');
    }
    if ($help_flag) {
        print usage_text();
        exit 0;
    }
    if ( $check_flag && $write_flag ) {
        usage_error('--check and --write are mutually exclusive');
    }
    my $mode = $write_flag ? 'write' : 'check';

    if ( defined $version_arg && $version_arg !~ $VERSION_PATTERN ) {
        usage_error('--version must be X.Y.Z without leading zeros');
    }
    if ( defined $checksum_arg ) {
        if ( $checksum_arg !~ $SHA256_PATTERN ) {
            usage_error(
                '--source-sha256 must be exactly 64 hexadecimal characters');
        }
        $checksum_arg = lc $checksum_arg;
    }
    if ( defined $date_arg ) {
        my ( $normalized, $date_error ) = validate_changelog_date($date_arg);
        usage_error("--changelog-date: $date_error") unless defined $normalized;
        $date_arg = $normalized;
    }
    if ( $mode eq 'write' ) {
        usage_error('--write requires --version') unless defined $version_arg;
        usage_error('--write requires --source-sha256')
          unless defined $checksum_arg;
    }
    return $mode;
}
my $mode = parse_options();

sub resolve_tree {
    $root = File::Spec->rel2abs( $tree_arg // $default_root );
    my $resolved_root = abs_path($root);
    if ( !defined $resolved_root || !-d $resolved_root || !-r $resolved_root ) {
        usage_error('--tree must name a readable directory');
    }
    $root = $resolved_root;
    return;
}

sub resolve_date {
    my $date = $date_arg;
    if ( !defined $date ) {
        if ( defined $ENV{SOURCE_DATE_EPOCH} && length $ENV{SOURCE_DATE_EPOCH} )
        {
            my ( $epoch_date, $epoch_error ) =
              date_from_epoch_utc( $ENV{SOURCE_DATE_EPOCH} );
            usage_error("SOURCE_DATE_EPOCH: $epoch_error")
              unless defined $epoch_date;
            $date = $epoch_date;
        }
        else {
            $date = resolve_repository_date( $DEBIAN_CHANGELOG, undef );
            $date = resolve_repository_date( $RPM_STABLE, 'Thu Jan 01 1970' )
              unless defined $date;
        }
    }
    return $date;
}

resolve_tree();
my $date = resolve_date();
my @diagnostics;
my @pending;
my %queued_path;

sub prepare_header {
    my ( $header_text, $header_error ) =
      read_raw( tree_path($PRODUCT_VERSION_HEADER) );
    if ( defined $header_error ) {
        problem_text("$PRODUCT_VERSION_HEADER: $header_error");
        exit 1;
    }
    my ( $header_version, $parse_error ) = parse_product_version($header_text);
    if ( !defined $header_version ) {
        problem_text("$PRODUCT_VERSION_HEADER: $parse_error");
        exit 1;
    }

    my $target_version = $mode eq 'write' ? $version_arg : $header_version;
    if (   $mode eq 'check'
        && defined $version_arg
        && $version_arg ne $header_version )
    {
        push @diagnostics,
          "$PRODUCT_VERSION_HEADER: version $header_version does not match "
          . "--version $version_arg";
    }

    if ( $mode eq 'write' ) {
        my $updated_header =
          update_version_header( $header_text, $target_version );
        queue_write(
            \@pending,
            \%queued_path,
            {
                label  => $PRODUCT_VERSION_HEADER,
                path   => tree_path($PRODUCT_VERSION_HEADER),
                old    => $header_text,
                new    => $updated_header,
                exists => 1,
            }
        );
    }
    return $target_version;
}

my $target_version = prepare_header();
my @editable_files = (
    $RPM_STABLE, $RPM_GIT, $FORMULA, $OPENBSD_MAKEFILE,
    ( map { "man/$_.1" } @MAN_PAGES ), $I2PDCTL,
);
my %raw;

sub read_metadata {
    for my $relative (@editable_files) {
        my ( $text, $error ) = read_raw( tree_path($relative) );
        if ( defined $error ) {
            push @diagnostics, "$relative: $error";
            next;
        }
        $raw{$relative} = $text;
    }
    return;
}

sub read_source_checksum {
    my ( $source_sha_text, $source_sha_error ) =
      read_raw( tree_path($RPM_SOURCE_SHA) );
    if ( defined $source_sha_error ) {
        if ( $mode eq 'write' && !-e tree_path($RPM_SOURCE_SHA) ) {
            $source_sha_text = undef;
        }
        else {
            push @diagnostics, "$RPM_SOURCE_SHA: $source_sha_error";
            $source_sha_text = undef;
        }
    }
    return $source_sha_text;
}

sub archive_identity {
    my ($source_sha_text) = @_;
    my $formula_sha;
    if ( defined $raw{$FORMULA}
        && $raw{$FORMULA} =~ /^[ \t]*sha256[ \t]+"([0-9a-fA-F]{64})"[ \t]*$/xm )
    {
        $formula_sha = lc $1;
    }
    my $source_sha;
    if ( defined $source_sha_text
        && $source_sha_text =~ /\A([0-9a-fA-F]{64})[ ]{2}$SOURCE_NAME\n?\z/x )
    {
        $source_sha = lc $1;
    }

    # Check published downloads independently of candidate product files.
    # Never allow a write to relabel the known predecessor archive.
    my $archive_version = $target_version;
    my %published_predecessor = (
        '4.2.0' => [
            '4.1.0',
'c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3'
        ],
        '4.3.0' => [
            '4.2.0',
'23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1'
        ],
        '4.3.1' => [
            '4.3.0',
'bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a'
        ],
    );
    my ($previous_version, $previous_sha) =
      @{ $published_predecessor{$target_version} // [] };
    if ( defined $previous_sha ) {
        if (   $mode eq 'check'
            && defined $source_sha
            && $source_sha eq $previous_sha )
        {
            $archive_version = $previous_version;
        }
        if ( $mode eq 'write' && $checksum_arg eq $previous_sha ) {
            problem_text(
                "cannot reuse the $previous_version source digest for $target_version"
            );
            exit 1;
        }
    }
    return ( $archive_version, select_checksum( $source_sha, $formula_sha ) );
}

sub select_checksum {
    my ( $source_sha, $formula_sha ) = @_;
    my $target_checksum = $checksum_arg;
    if ( $mode eq 'check' ) {
        $target_checksum //= $source_sha // $formula_sha;
        if (   defined $formula_sha
            && defined $source_sha
            && $formula_sha ne $source_sha )
        {
            push @diagnostics,
              "$FORMULA: sha256 $formula_sha differs from "
              . "$RPM_SOURCE_SHA $source_sha";
        }
    }
    return $target_checksum;
}

read_metadata();
my $source_sha_text = read_source_checksum();
my ( $archive_version, $target_checksum ) = archive_identity($source_sha_text);

sub prepare_checksum {
    if ( $mode eq 'write' ) {
        my $updated_source =
          expected_source_sha_content( $target_version, $target_checksum );
        queue_write(
            \@pending,
            \%queued_path,
            {
                label  => $RPM_SOURCE_SHA,
                path   => tree_path($RPM_SOURCE_SHA),
                old    => $source_sha_text,
                new    => $updated_source,
                exists => defined $source_sha_text ? 1 : 0,
            }
        );
    }
    elsif ( defined $source_sha_text ) {
        if ( defined $target_checksum ) {
            my ( $updated, $errors, $mismatches ) = transform_source_sha(
                $RPM_SOURCE_SHA,  $source_sha_text,
                $archive_version, $target_checksum
            );
            push @diagnostics, @{$errors}, @{$mismatches};
        }
        else {
            push @diagnostics,
              "$RPM_SOURCE_SHA: cannot determine expected source checksum";
        }
    }
    return;
}

sub transform_metadata {
    my ( $relative, $text ) = @_;
    if ( $relative eq $RPM_STABLE || $relative eq $RPM_GIT ) {
        return transform_rpm_spec( $relative, $text, $target_version, $date,
            $relative eq $RPM_GIT ? 1 : 0 );
    }
    if ( $relative eq $FORMULA ) {
        return transform_formula( $relative, $text, $archive_version,
            $target_checksum );
    }
    return transform_openbsd_makefile( $relative, $text, $target_version )
      if $relative eq $OPENBSD_MAKEFILE;
    return transform_i2pdctl( $relative, $text, $target_version )
      if $relative eq $I2PDCTL;
    return transform_man_page( $relative, $text, $target_version );
}

sub prepare_metadata {
    for my $relative (@editable_files) {
        my $text = $raw{$relative};
        next unless defined $text;

        if ( $relative eq $FORMULA && !defined $target_checksum ) {
            push @diagnostics,
              "$FORMULA: cannot determine expected source checksum";
            next;
        }
        my ( $updated, $errors, $mismatches ) =
          transform_metadata( $relative, $text );
        if ( $mode eq 'write' ) {
            push @diagnostics, @{$errors};
            queue_write(
                \@pending,
                \%queued_path,
                {
                    label  => $relative,
                    path   => tree_path($relative),
                    old    => $text,
                    new    => $updated,
                    exists => 1,
                }
            );
        }
        else {
            push @diagnostics, @{$errors}, @{$mismatches};
        }
    }
    return;
}

my %package_role_count = (
    arch_total  => 0,
    arch_stable => 0,
    artix_total => 0,
    artix_base  => 0,
    artix_init  => 0,
);

sub count_package_role {
    my ( $root_name, $analysis ) = @_;
    my $init_like = $analysis->{init_like};
    my $git_like  = $analysis->{git_like};
    if ( $root_name eq 'arch' ) {
        $package_role_count{arch_stable}++
          if !$init_like && !$git_like;
    }
    elsif ( $root_name eq 'artix' ) {
        if ($init_like) {
            $package_role_count{artix_init}++;
        }
        elsif ( !$git_like ) {
            $package_role_count{artix_base}++;
        }
    }
    return;
}

sub prepare_srcinfo {
    my ( $srcinfo_relative, $analysis ) = @_;
    return unless -e tree_path($srcinfo_relative);
    my ( $srcinfo_text, $srcinfo_error ) =
      read_raw( tree_path($srcinfo_relative) );
    if ( defined $srcinfo_error ) {
        push @diagnostics, "$srcinfo_relative: $srcinfo_error";
        return;
    }
    if ( $mode eq 'write' ) {
        if ( defined $target_checksum ) {
            my ( $updated_srcinfo, $src_errors, $src_mismatches ) =
              transform_srcinfo(
                $srcinfo_relative, $srcinfo_text, $archive_version,
                $target_checksum,  $analysis
              );
            push @diagnostics, @{$src_errors};
            if ( !@{$src_errors} ) {
                my ( $replay_text, $replay_errors, $replay_mismatches ) =
                  transform_srcinfo(
                    $srcinfo_relative, $updated_srcinfo, $archive_version,
                    $target_checksum,  $analysis
                  );
                push @diagnostics, @{$replay_errors}, @{$replay_mismatches};
            }
            queue_write(
                \@pending,
                \%queued_path,
                {
                    label  => $srcinfo_relative,
                    path   => tree_path($srcinfo_relative),
                    old    => $srcinfo_text,
                    new    => $updated_srcinfo,
                    exists => 1,
                }
            );
        }
        else {
            push @diagnostics,
              "$srcinfo_relative: cannot determine expected source checksum";
        }
    }
    else {
        my ( $updated_srcinfo, $src_errors, $src_mismatches ) =
          transform_srcinfo(
            $srcinfo_relative, $srcinfo_text, $archive_version,
            $target_checksum,  $analysis
          );
        push @diagnostics, @{$src_errors}, @{$src_mismatches};
    }
    return;
}

sub prepare_pkgbuilds {
    for my $relative ( discover_pkgbuilds() ) {
        my $root_name = $relative =~ m{\Acontrib/(arch|artix)/}x ? $1 : '';
        $package_role_count{"${root_name}_total"}++;
        my ( $pkgbuild_text, $pkgbuild_error ) =
          read_raw( tree_path($relative) );
        if ( defined $pkgbuild_error ) {
            push @diagnostics, "$relative: $pkgbuild_error";
            next;
        }
        my $srcinfo_relative;
        for my $candidate ( srcinfo_candidates_for($relative) ) {
            if ( -e tree_path($candidate) ) {
                $srcinfo_relative = $candidate;
                last;
            }
        }
        if ( !defined $srcinfo_relative ) {
            my @candidates = srcinfo_candidates_for($relative);
            $srcinfo_relative = $candidates[0];
            push @diagnostics, "$relative: missing paired $candidates[0]";
        }

        if ( !defined $target_checksum ) {
            push @diagnostics,
              "$relative: cannot determine expected source checksum";
            next;
        }
        my ( $updated_pkgbuild, $pkg_errors, $pkg_mismatches ) =
          transform_pkgbuild( $relative, $pkgbuild_text,
            $archive_version, $target_checksum );
        push @diagnostics, @{$pkg_errors};
        push @diagnostics, @{$pkg_mismatches} if $mode eq 'check';
        my $analysis =
          inspect_pkgbuild( $relative,
            $mode eq 'write' ? $updated_pkgbuild : $pkgbuild_text,
            $archive_version, $target_checksum );
        count_package_role( $root_name, $analysis );
        if ( $mode eq 'write' ) {
            if ( !@{$pkg_errors} ) {
                push @diagnostics, @{ $analysis->{errors} },
                  @{ $analysis->{mismatches} };
            }
            queue_write(
                \@pending,
                \%queued_path,
                {
                    label  => $relative,
                    path   => tree_path($relative),
                    old    => $pkgbuild_text,
                    new    => $updated_pkgbuild,
                    exists => 1,
                }
            );
        }
        prepare_srcinfo( $srcinfo_relative, $analysis );
    }
    return;
}

sub check_package_roles {
    push @diagnostics,
      'contrib/arch: missing maintained Arch PKGBUILD and .SRCINFO files'
      unless $package_role_count{arch_total};
    push @diagnostics, 'contrib/arch: missing a stable (non-VCS) Arch PKGBUILD'
      unless $package_role_count{arch_stable};
    push @diagnostics,
      'contrib/artix: missing maintained Artix PKGBUILD and .SRCINFO files'
      unless $package_role_count{artix_total};
    push @diagnostics, 'contrib/artix: missing an Artix base PKGBUILD'
      unless $package_role_count{artix_base};
    push @diagnostics, 'contrib/artix: missing an Artix init/service PKGBUILD'
      unless $package_role_count{artix_init};
    return;
}

sub prepare_tap {
    return unless defined $tap_arg;
    my $tap_path     = File::Spec->rel2abs($tap_arg);
    my $formula_path = tree_path($FORMULA);
    my $formula_real = -e $formula_path ? abs_path($formula_path) : undef;
    my $tap_real     = -e $tap_path     ? abs_path($tap_path)     : undef;
    my $same_formula =
         defined $formula_real
      && defined $tap_real
      && $formula_real eq $tap_real;

    if ( !$same_formula ) {
        my ( $tap_text, $tap_error ) = read_raw($tap_path);
        if ( defined $tap_error ) {
            push @diagnostics, "$tap_path: $tap_error";
        }
        elsif ( !defined $target_checksum ) {
            push @diagnostics,
              "$tap_path: cannot determine expected source checksum";
        }
        else {
            my ( $updated, $errors, $mismatches ) =
              transform_formula( $tap_path, $tap_text, $archive_version,
                $target_checksum );
            if ( $mode eq 'write' ) {
                push @diagnostics, @{$errors};
                queue_write(
                    \@pending,
                    \%queued_path,
                    {
                        label  => $tap_path,
                        path   => $tap_path,
                        old    => $tap_text,
                        new    => $updated,
                        exists => 1,
                    }
                );
            }
            else {
                push @diagnostics, @{$errors}, @{$mismatches};
            }
        }
    }
    return;
}

sub check_other_packages {
    my ( $static_text, $static_error ) = read_raw( tree_path($STATIC_SPEC) );
    if ( defined $static_error ) {
        push @diagnostics, "$STATIC_SPEC: $static_error";
    }
    else {
        push @diagnostics, @{ check_static_spec( $STATIC_SPEC, $static_text ) };
    }

    my ( $debian_text, $debian_error ) =
      read_raw( tree_path($DEBIAN_CHANGELOG) );
    if ( defined $debian_error ) {
        push @diagnostics, "$DEBIAN_CHANGELOG: $debian_error";
    }
    else {
        push @diagnostics,
          @{
            check_debian_changelog( $DEBIAN_CHANGELOG, $debian_text,
                $target_version )
          };
    }

    my $android_path = tree_path($ANDROID_BUILD_GRADLE);
    if ( -e $android_path ) {
        my ( $android_text, $android_error ) = read_raw($android_path);
        if ( defined $android_error ) {
            push @diagnostics, "$ANDROID_BUILD_GRADLE: $android_error";
        }
        else {
            push @diagnostics,
              @{
                check_android_versions( $ANDROID_BUILD_GRADLE, $android_text,
                    $target_version )
              };
        }
    }
    return;
}

prepare_checksum();
prepare_metadata();
prepare_pkgbuilds();
check_package_roles();
prepare_tap();
check_other_packages() if $mode eq 'check';
if ( $mode eq 'check' ) {
    if (@diagnostics) {
        problem_text($_) for @diagnostics;
        exit 1;
    }
    print "update-packaging-metadata: packaging metadata is consistent "
      . "for $target_version\n";
    exit 0;
}

if (@diagnostics) {
    problem_text($_) for @diagnostics;
    exit 1;
}

my @summary;
for my $entry (@pending) {
    my $old = $entry->{old};
    if ( $entry->{exists} && defined $old && $old eq $entry->{new} ) {
        push @summary, "unchanged $entry->{label}";
        next;
    }
    my $ok = eval {
        write_atomic( $entry->{path}, $entry->{new} );
        1;
    };
    if ( !$ok ) {
        my $error = $@ || 'unknown write failure';
        $error =~ s/\s+\z//x;
        problem_text($error);
        exit 1;
    }
    push @summary,
      ( $entry->{exists} ? 'updated' : 'created' ) . " $entry->{label}";
}

print "update-packaging-metadata: target version $target_version\n";
print "  $_\n" for @summary;
print "  note: debian/changelog, Android version surfaces and "
  . "historical release documents are not rewritten\n";
exit 0;

=head1 ARCH AND ARTIX RECIPES

Arch recipes are discovered recursively under F<contrib/arch> and Artix
recipes under F<contrib/artix> as F<PKGBUILD> (or F<PKGBUILD->suffix) files.
Each recipe must have a generated F<.SRCINFO> sidecar in the same directory.
The maintained inventory must include an Arch stable recipe plus an Artix
base recipe and an Artix init/service recipe. Local-only init recipes may use
local source entries or empty source arrays. Every recipe's F<pkgver>
must match the published archive version. Each F<pkgrel> must be a positive
Arch revision.

During 4.3.1 preparation, C<--check> accepts the pinned 4.3.0 digest
only with 4.3.0 download metadata. Product files still follow the
4.3.1 header. C<--write> requires a new digest for 4.3.1. The same
transition rule covers the earlier 4.3.0/4.2.0 and 4.2.0/4.1.0
fixtures.

Stable release sources must be named
C<openi2pd-X.Y.Z-source.tar.gz>, use the GitHub release URL for the matching
F<vX.Y.Z> tag and carry the digest from F<contrib/rpm/source.sha256> (or the
supplied C<--source-sha256>); C<SKIP> is rejected for a stable release
archive. Git recipes must use a declared C<git+https://github.com/daviduhden/openi2pd>
VCS source with C<SKIP> and must not invent a hexadecimal checksum. The
generated F<.SRCINFO> F<pkgver>, F<pkgrel>, F<source> and F<sha256sums>
entries are checked against the recipe and updated with it. No C<makepkg>
invocation is performed.

=head1 NAME

update-packaging-metadata.pl - check or synchronize OpenI2Pd packaging metadata

=head1 SYNOPSIS

    perl tools/scripts/update-packaging-metadata.pl [--check] [--tree ROOT]
    perl tools/scripts/update-packaging-metadata.pl --write --version X.Y.Z \
        --source-sha256 HEX [--changelog-date "Day Mon DD YYYY"] \
        [--tap-formula PATH] [--tree ROOT]

=head1 DESCRIPTION

The default C<--check> mode reads the tree without modifying it. It parses
F<libi2pd/version.h> with the same strict product-triple contract as
F<build/cmake_modules/Version.cmake>, then checks the RPM specs and checksum
manifest, Homebrew formula, optional tap formula, OpenBSD port tag, six
canonical manual pages, F<i2pdctl> version, Arch and Artix PKGBUILD files with
their paired F<.SRCINFO> metadata, static RPM template, Debian changelog first
entry and Android version fields when F<android/app/build.gradle> exists.
Arch stable recipes must use the published release archive name, URL and
SHA-256 from F<contrib/rpm/source.sha256>; VCS recipes must use a declared
F<git+> source with C<SKIP> and no invented checksum. Package F<pkgver> and
F<pkgrel> values and the statically comparable F<.SRCINFO> fields must agree.

C<--write> requires both C<--version> and C<--source-sha256>. It computes every
new file body in memory, validates required patterns before touching the
filesystem, and then atomically replaces only changed files using a temporary
file in the same directory and rename. Existing file permissions are
preserved. It updates only C<MAJOR>/C<MINOR>/C<MICRO> in F<version.h>; the
product patch and I2P wire-version lines are left untouched.

RPM changelog entries are prepended only when the first entry does not already
record the target release. Existing changelog entries remain byte-for-byte
intact. Unless C<--changelog-date> is supplied, the entry date is derived
without the shell or local time: a non-empty C<SOURCE_DATE_EPOCH> is
converted to UTC, otherwise the top F<debian/changelog> UTC date is used, and
finally C<Thu Jan 01 1970> is the deterministic fallback. Supplied dates and
dates read from the source must have a valid calendar day and matching
weekday. The checksum must be supplied by the caller from the published source
asset; the script never downloads or invents one.

The script deliberately does not rewrite F<debian/changelog> entries
(historical entries remain untouched), F<android/app/build.gradle>,
F<CHANGELOG.md>, F<RELEASE.md>, historical release-readiness registers or
release assets. Check mode reports Debian and Android mismatches; write mode
prints a reminder to update them separately.

=head1 OUTPUT AND EXIT STATUS

Check success and write summaries go to STDOUT. Diagnostics go to STDERR.
Exit status 0 means check success or a completed write; 1 means a metadata
mismatch, validation failure or file operation failure; 2 means invalid
command-line usage or a malformed option value.

=head1 DEPENDENCIES

Core Perl 5.16 modules only: Cwd, File::Basename, File::Spec, File::Temp,
FindBin and Getopt::Long. Calendar validation and UTC conversion are pure Perl
arithmetic; no GNU C<date>, shell invocation, network access, compiler or
package manager is used.

=head1 PORTABILITY

The script uses only lexical file handles, portable path handling and
F<File::Temp> same-directory temporary files. It is designed to run on the
OpenBSD base interpreter and on Linux distribution Perl.

=cut
