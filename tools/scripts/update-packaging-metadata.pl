#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: update packaging metadata.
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

use Cwd           qw(abs_path);
use File::Basename qw(dirname);
use File::Spec;
use File::Temp     qw(tempfile);
use FindBin        qw($Bin);
use Getopt::Long   qw(GetOptionsFromArray);

my $VERSION_PATTERN =
  qr/\A(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\z/;
my $SHA256_PATTERN = qr/\A[0-9a-fA-F]{64}\z/;
my $DATE_PATTERN = qr/\A
  (?:Mon|Tue|Wed|Thu|Fri|Sat|Sun)
  [ ]
  (?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)
  [ ]
  (?:0[1-9]|[12][0-9]|3[01])
  [ ]
  [0-9]{4}
\z/x;

my $PRODUCT_VERSION_HEADER = 'libi2pd/version.h';
my $RPM_STABLE            = 'contrib/rpm/i2pd.spec';
my $RPM_GIT               = 'contrib/rpm/i2pd-git.spec';
my $RPM_SOURCE_SHA        = 'contrib/rpm/source.sha256';
my $FORMULA               = 'contrib/homebrew/Formula/openi2pd.rb';
my $OPENBSD_MAKEFILE      = 'contrib/openbsd/port/Makefile';
my $STATIC_SPEC           = 'contrib/static/i2pd.spec';
my $I2PDCTL               = 'tools/scripts/i2pdctl';
my $DEBIAN_CHANGELOG      = 'debian/changelog';
my $ANDROID_BUILD_GRADLE  = 'android/app/build.gradle';
my @MAN_PAGES             = qw(i2pd i2pd-tui i2pdctl openi2pd-tools);

my $root;

sub usage_text {
    return <<'USAGE';
usage: update-packaging-metadata.pl [--check|--write] [options]

Check or synchronize openi2pd packaging metadata from libi2pd/version.h.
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
                            (default for --write: current local time)
  --help                    Show this help on stdout and exit 0

Updated by --write:
  libi2pd/version.h (MAJOR/MINOR/MICRO only; product patch untouched)
  contrib/rpm/i2pd.spec and contrib/rpm/i2pd-git.spec
  contrib/rpm/source.sha256
  contrib/homebrew/Formula/openi2pd.rb (and --tap-formula, if supplied)
  contrib/openbsd/port/Makefile
  man/i2pd.1, man/i2pd-tui.1, man/i2pdctl.1, man/openi2pd-tools.1
  tools/scripts/i2pdctl

Checked but never rewritten:
  contrib/static/i2pd.spec, debian/changelog and Android versionName/
  versionCode when android/app/build.gradle exists. Historical release
  notes, readiness registers and release assets are never modified.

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
    return File::Spec->catfile($root, split m{/}x, $relative);
}

sub read_raw {
    my ($path) = @_;
    if (!-e $path) {
        return (undef, 'file is missing');
    }
    if (!-f $path) {
        return (undef, 'not a regular file');
    }
    open my $handle, '<:raw', $path or return (undef, "cannot read: $!");
    local $/ = undef;
    my $content = <$handle>;
    close $handle or return (undef, "cannot close: $!");
    return (defined $content ? $content : '', undef);
}

sub write_atomic {
    my ($path, $contents) = @_;
    my $directory = dirname($path);
    my $mode      = 0644;
    if (-e $path) {
        my @info = stat $path;
        die "cannot stat $path: $!\n" unless @info;
        die "refusing to replace non-regular file $path\n" unless -f $path;
        $mode = $info[2] & 07777;
    }
    my ($handle, $temporary) =
      tempfile('.openi2pd-metadata-XXXXXX', DIR => $directory, UNLINK => 0);
    if (!binmode $handle) {
        close $handle;
        unlink $temporary;
        die "cannot switch $path to binary mode\n";
    }
    if (!print {$handle} $contents) {
        my $error = $!;
        close $handle;
        unlink $temporary;
        die "cannot write $path: $error\n";
    }
    if (!close $handle) {
        my $error = $!;
        unlink $temporary;
        die "cannot close temporary file for $path: $error\n";
    }
    if (!chmod $mode, $temporary) {
        my $error = $!;
        unlink $temporary;
        die "cannot set permissions on temporary file for $path: $error\n";
    }
    if (!rename $temporary, $path) {
        my $error = $!;
        unlink $temporary;
        die "cannot replace $path: $error\n";
    }
    return;
}

sub count_matches {
    my ($text, $regex) = @_;
    my $count = 0;
    while ($text =~ /$regex/mg) {
        ++$count;
    }
    return $count;
}

sub parse_product_version {
    my ($text) = @_;
    my @lines = split /\n/, $text, -1;
    my %value;
    for my $field (qw(MAJOR MINOR MICRO)) {
        my @rows = grep { /\A#define I2PD_VERSION_\Q$field\E / } @lines;
        if (@rows != 1) {
            return (
                undef,
                "missing or duplicate product $field declaration"
            );
        }
        my ($number) =
          $rows[0] =~ /\A#define I2PD_VERSION_\Q$field\E (0|[1-9][0-9]*)\z/;
        if (!defined $number) {
            return (undef, "invalid product $field declaration");
        }
        $value{$field} = $number;
    }
    return ("$value{MAJOR}.$value{MINOR}.$value{MICRO}", undef);
}

sub update_version_header {
    my ($text, $version) = @_;
    my ($major, $minor, $micro) = split /\./, $version, 3;
    my %replacement = (
        MAJOR => $major,
        MINOR => $minor,
        MICRO => $micro,
    );
    my @lines = split /\n/, $text, -1;
    for my $line (@lines) {
        if ($line =~ /\A#define I2PD_VERSION_(MAJOR|MINOR|MICRO) /) {
            my $field = $1;
            $line = "#define I2PD_VERSION_$field $replacement{$field}";
        }
    }
    return join "\n", @lines;
}

sub expected_source_sha_content {
    my ($version, $checksum) = @_;
    return "$checksum  openi2pd-$version-source.tar.gz\n";
}

sub transform_rpm_spec {
    my ($label, $text, $version, $date, $is_git) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;

    my $version_regex = qr/^Version:[ \t]*(\S+)[ \t]*$/m;
    my $version_count = count_matches($updated, $version_regex);
    if ($version_count != 1) {
        push @errors, "$label: missing or duplicate Version line";
    }
    else {
        my ($old_version) = $updated =~ $version_regex;
        push @mismatches,
          "$label: Version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~ s/^(Version:[ \t]*)\S+([ \t]*)$/${1}${version}${2}/m;
    }

    my $source_expected = $is_git
      ? 'https://github.com/daviduhden/openi2pd/archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz'
      : 'https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz';
    my $source_regex = qr/^Source0:[ \t]*(\S+)[ \t]*$/m;
    my $source_count = count_matches($updated, $source_regex);
    if ($source_count != 1) {
        push @errors, "$label: missing or duplicate Source0 line";
    }
    else {
        my ($old_source) = $updated =~ $source_regex;
        push @mismatches,
          "$label: Source0 is $old_source, expected $source_expected"
          if $old_source ne $source_expected;
        $updated =~
          s/^(Source0:[ \t]*)\S+([ \t]*)$/${1}${source_expected}${2}/m;
    }

    my $changelog_regex = qr/^%changelog[ \t]*$/m;
    my $changelog_count = count_matches($updated, $changelog_regex);
    if ($changelog_count != 1) {
        push @errors, "$label: missing or duplicate %changelog section";
        return ($updated, \@errors, \@mismatches);
    }

    my ($head, $tail) =
      $updated =~ /\A(.*?^%changelog[ \t]*\n)(.*)\z/ms;
    if (!defined $head) {
        push @errors, "$label: malformed %changelog section";
        return ($updated, \@errors, \@mismatches);
    }

    my $top_line;
    if ($tail =~ /\A(?:[ \t]*\n)*(\*[^\n]*)$/m) {
        $top_line = $1;
    }
    my $top_version;
    if (defined $top_line && $top_line =~ /[ \t]-[ \t]*(\S+)[ \t]*\z/) {
        $top_version = $1;
    }
    my $expected_release = "$version-1";
    if (!defined $top_version || $top_version ne $expected_release) {
        push @mismatches,
          "$label: top changelog entry is "
          . (defined $top_version ? $top_version : 'missing')
          . ", expected $expected_release";
        my $entry =
            "* $date openi2pd maintainers "
          . "<daviduhden\@users.noreply.github.com> - $expected_release\n"
          . "- Release $version.\n\n";
        $updated = $head . $entry . $tail;
    }

    return ($updated, \@errors, \@mismatches);
}

sub transform_formula {
    my ($label, $text, $version, $checksum) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $expected_url =
        'https://github.com/daviduhden/openi2pd/releases/download/'
      . "v$version/openi2pd-$version-source.tar.gz";

    my $url_regex = qr/^([ \t]*url[ \t]+)"([^"]+)"([ \t]*)$/m;
    my $url_value_regex = qr/^[ \t]*url[ \t]+"([^"]+)"[ \t]*$/m;
    my $url_count = count_matches($updated, $url_regex);
    if ($url_count != 1) {
        push @errors, "$label: missing or duplicate url line";
    }
    else {
        my ($old_url) = $updated =~ $url_value_regex;
        push @mismatches,
          "$label: url is $old_url, expected $expected_url"
          if $old_url ne $expected_url;
        my $quoted = '"' . $expected_url . '"';
        $updated =~
          s/^([ \t]*url[ \t]+)"[^"]+"([ \t]*)$/${1}${quoted}${2}/m;
    }

    my $sha_regex = qr/^([ \t]*sha256[ \t]+)"([0-9a-fA-F]{64})"([ \t]*)$/m;
    my $sha_value_regex =
      qr/^[ \t]*sha256[ \t]+"([0-9a-fA-F]{64})"[ \t]*$/m;
    my $sha_count = count_matches($updated, $sha_regex);
    if ($sha_count != 1) {
        push @errors, "$label: missing or duplicate sha256 line";
    }
    else {
        my ($old_sha) = $updated =~ $sha_value_regex;
        push @mismatches,
          "$label: sha256 is $old_sha, expected $checksum"
          if lc($old_sha) ne $checksum;
        my $quoted = '"' . $checksum . '"';
        $updated =~
          s/^([ \t]*sha256[ \t]+)"[0-9a-fA-F]{64}"([ \t]*)$/${1}${quoted}${2}/m;
    }

    my $version_regex = qr/^[ \t]*version[ \t]+"([^"]+)"[ \t]*$/m;
    my $version_count = count_matches($updated, $version_regex);
    if ($version_count > 1) {
        push @errors, "$label: duplicate version line";
    }
    elsif ($version_count == 1) {
        my ($old_version) = $updated =~ $version_regex;
        push @mismatches,
          "$label: version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
          s/^([ \t]*version[ \t]+)"[^"]+"([ \t]*)$/${1}"${version}"${2}/m;
    }

    return ($updated, \@errors, \@mismatches);
}

sub transform_source_sha {
    my ($label, $text, $version, $checksum) = @_;
    my @errors;
    my @mismatches;
    my $expected = expected_source_sha_content($version, $checksum);
    if (!defined $text) {
        push @mismatches, "$label: source checksum file is missing";
        return ($expected, \@errors, \@mismatches);
    }
    my $expected_name = "openi2pd-$version-source.tar.gz";
    if ($text =~ /\A([0-9a-fA-F]{64})  ([^\n]+)\n?\z/) {
        my ($old_checksum, $old_name) = ($1, $2);
        push @mismatches,
          "$label: archive is $old_name, expected $expected_name"
          if $old_name ne $expected_name;
        push @mismatches,
          "$label: sha256 is $old_checksum, expected $checksum"
          if lc($old_checksum) ne $checksum;
    }
    else {
        push @mismatches,
          "$label: malformed source checksum content; expected "
          . "$expected_name with sha256 $checksum";
    }
    return ($expected, \@errors, \@mismatches);
}

sub transform_openbsd_makefile {
    my ($label, $text, $version) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $expected = "v$version";
    my $regex = qr/^GH_TAGNAME[ \t]*=[ \t]*(\S+)[ \t]*$/m;
    my $count = count_matches($updated, $regex);
    if ($count != 1) {
        push @errors, "$label: missing or duplicate GH_TAGNAME line";
    }
    else {
        my ($old_tag) = $updated =~ $regex;
        push @mismatches,
          "$label: GH_TAGNAME is $old_tag, expected $expected"
          if $old_tag ne $expected;
        $updated =~
          s/^(GH_TAGNAME[ \t]*=[ \t]*)\S+([ \t]*)$/${1}${expected}${2}/m;
    }
    return ($updated, \@errors, \@mismatches);
}

sub transform_man_page {
    my ($label, $text, $version) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $regex = qr/^\.Os[ \t]+openi2pd[ \t]+(\S+)[ \t]*$/m;
    my $count = count_matches($updated, $regex);
    if ($count != 1) {
        push @errors, "$label: missing or duplicate .Os openi2pd line";
    }
    else {
        my ($old_version) = $updated =~ $regex;
        push @mismatches,
          "$label: .Os openi2pd version is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
          s/^(\.Os[ \t]+openi2pd[ \t]+)\S+([ \t]*)$/${1}${version}${2}/m;
    }
    return ($updated, \@errors, \@mismatches);
}

sub transform_i2pdctl {
    my ($label, $text, $version) = @_;
    my @errors;
    my @mismatches;
    my $updated = $text;
    my $regex = qr/^(my \$VERSION = ')([^']+)(';)[ \t]*$/m;
    my $value_regex = qr/^my \$VERSION = '([^']+)';[ \t]*$/m;
    my $count = count_matches($updated, $regex);
    if ($count != 1) {
        push @errors, "$label: missing or duplicate my \$VERSION line";
    }
    else {
        my ($old_version) = $updated =~ $value_regex;
        push @mismatches,
          "$label: my \$VERSION is $old_version, expected $version"
          if $old_version ne $version;
        $updated =~
          s/^(my \$VERSION = ')[^']+(';)([ \t]*)$/${1}${version}${2}${3}/m;
    }
    return ($updated, \@errors, \@mismatches);
}

sub check_static_spec {
    my ($label, $text) = @_;
    my @mismatches;
    my $count = count_matches($text, qr/^Version:[ \t]*%\{ver\}[ \t]*$/m);
    if ($count != 1) {
        push @mismatches, "$label: Version must remain %{ver}";
    }
    return \@mismatches;
}

sub check_debian_changelog {
    my ($label, $text, $version) = @_;
    my @mismatches;
    my ($first_line) = $text =~ /\A([^\n]*)/;
    if (!defined $first_line
        || $first_line !~ /\Ai2pd \(\Q$version\E-/)
    {
        my $shown = defined $first_line ? $first_line : '(missing)';
        push @mismatches,
          "$label: first entry is '$shown', expected i2pd ($version-1)";
    }
    return \@mismatches;
}

sub check_android_versions {
    my ($label, $text, $version) = @_;
    my @mismatches;
    my $name_regex = qr/^[ \t]*versionName[ \t]+"([^"]+)"[ \t]*$/m;
    my $name_count = count_matches($text, $name_regex);
    if ($name_count != 1) {
        push @mismatches, "$label: missing or duplicate versionName";
    }
    else {
        my ($old_name) = $text =~ $name_regex;
        push @mismatches,
          "$label: versionName is $old_name, expected $version"
          if $old_name ne $version;
    }

    my ($major, $minor, $micro) = split /\./, $version, 3;
    my $base = $major * 1_000_000 + $minor * 10_000 + $micro * 100;
    my @fields = (
        [ 'versionCode', qr/^[ \t]*versionCode[ \t]+([0-9]+)[ \t]*$/m ],
        [
            'i2pdBaseVersionCode',
            qr/^[ \t]*def i2pdBaseVersionCode[ \t]*=[ \t]*([0-9]+)[ \t]*$/m
        ],
    );
    for my $field (@fields) {
        my ($name, $regex) = @{$field};
        my $count = count_matches($text, $regex);
        if ($count != 1) {
            push @mismatches, "$label: missing or duplicate $name";
        }
        else {
            my ($old_value) = $text =~ $regex;
            push @mismatches,
              "$label: $name is $old_value, expected $base"
              if $old_value ne "$base";
        }
    }
    return \@mismatches;
}

sub queue_write {
    my ($pending, $seen, $entry) = @_;
    my $key = abs_path($entry->{path});
    $key = File::Spec->rel2abs($entry->{path}) unless defined $key;
    return if $seen->{$key};
    $seen->{$key} = 1;
    push @{$pending}, $entry;
    return;
}

my $default_root = File::Spec->rel2abs(
    File::Spec->catdir($Bin, File::Spec->updir, File::Spec->updir));
my ($check_flag, $write_flag, $help_flag);
my ($version_arg, $checksum_arg, $tree_arg, $tap_arg, $date_arg);

Getopt::Long::Configure(qw(no_auto_abbrev no_ignore_case));
my $options_ok = GetOptionsFromArray(
    \@ARGV,
    'check'           => \$check_flag,
    'write'           => \$write_flag,
    'version=s'       => \$version_arg,
    'source-sha256=s' => \$checksum_arg,
    'tree=s'          => \$tree_arg,
    'tap-formula=s'   => \$tap_arg,
    'changelog-date=s' => \$date_arg,
    'help'            => \$help_flag,
);
if (!$options_ok || @ARGV) {
    usage_error('invalid arguments; use --help');
}
if ($help_flag) {
    print usage_text();
    exit 0;
}
if ($check_flag && $write_flag) {
    usage_error('--check and --write are mutually exclusive');
}
my $mode = $write_flag ? 'write' : 'check';

if (defined $version_arg && $version_arg !~ $VERSION_PATTERN) {
    usage_error('--version must be X.Y.Z without leading zeros');
}
if (defined $checksum_arg) {
    if ($checksum_arg !~ $SHA256_PATTERN) {
        usage_error(
            '--source-sha256 must be exactly 64 hexadecimal characters'
        );
    }
    $checksum_arg = lc $checksum_arg;
}
if (defined $date_arg && $date_arg !~ $DATE_PATTERN) {
    usage_error('--changelog-date must use "Day Mon DD YYYY"');
}
if ($mode eq 'write') {
    usage_error('--write requires --version') unless defined $version_arg;
    usage_error('--write requires --source-sha256')
      unless defined $checksum_arg;
}

$root = File::Spec->rel2abs($tree_arg // $default_root);
my $resolved_root = abs_path($root);
if (!defined $resolved_root || !-d $resolved_root || !-r $resolved_root) {
    usage_error('--tree must name a readable directory');
}
$root = $resolved_root;

my $date = $date_arg;
if (!defined $date) {
    my @weekday = qw(Sun Mon Tue Wed Thu Fri Sat);
    my @month   = qw(Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec);
    my @now     = localtime time;
    $date = sprintf '%s %s %02d %04d',
      $weekday[$now[6]], $month[$now[4]], $now[3], $now[5] + 1900;
}

my @diagnostics;
my @pending;
my %queued_path;

my ($header_text, $header_error) = read_raw(tree_path($PRODUCT_VERSION_HEADER));
if (defined $header_error) {
    problem_text("$PRODUCT_VERSION_HEADER: $header_error");
    exit 1;
}
my ($header_version, $parse_error) = parse_product_version($header_text);
if (!defined $header_version) {
    problem_text("$PRODUCT_VERSION_HEADER: $parse_error");
    exit 1;
}

my $target_version = $mode eq 'write' ? $version_arg : $header_version;
if ($mode eq 'check' && defined $version_arg
    && $version_arg ne $header_version)
{
    push @diagnostics,
        "$PRODUCT_VERSION_HEADER: version $header_version does not match "
      . "--version $version_arg";
}

if ($mode eq 'write') {
    my $updated_header =
      update_version_header($header_text, $target_version);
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

my @editable_files = (
    $RPM_STABLE,
    $RPM_GIT,
    $FORMULA,
    $OPENBSD_MAKEFILE,
    (map { "man/$_.1" } @MAN_PAGES),
    $I2PDCTL,
);
my %raw;
for my $relative (@editable_files) {
    my ($text, $error) = read_raw(tree_path($relative));
    if (defined $error) {
        push @diagnostics, "$relative: $error";
        next;
    }
    $raw{$relative} = $text;
}

my ($source_sha_text, $source_sha_error) =
  read_raw(tree_path($RPM_SOURCE_SHA));
if (defined $source_sha_error) {
    if ($mode eq 'write' && !-e tree_path($RPM_SOURCE_SHA)) {
        $source_sha_text = undef;
    }
    elsif ($mode eq 'check') {
        push @diagnostics, "$RPM_SOURCE_SHA: $source_sha_error";
        $source_sha_text = undef;
    }
    else {
        push @diagnostics, "$RPM_SOURCE_SHA: $source_sha_error";
        $source_sha_text = undef;
    }
}

my $formula_sha;
if (defined $raw{$FORMULA}
    && $raw{$FORMULA} =~
    /^[ \t]*sha256[ \t]+"([0-9a-fA-F]{64})"[ \t]*$/m)
{
    $formula_sha = lc $1;
}
my $source_sha;
if (defined $source_sha_text
    && $source_sha_text =~
    /\A([0-9a-fA-F]{64})  openi2pd-[0-9]+\.[0-9]+\.[0-9]+-source\.tar\.gz\n?\z/)
{
    $source_sha = lc $1;
}

my $target_checksum = $mode eq 'write' ? $checksum_arg : undef;
if ($mode eq 'check') {
    if (defined $checksum_arg) {
        $target_checksum = $checksum_arg;
    }
    elsif (defined $source_sha) {
        $target_checksum = $source_sha;
    }
    elsif (defined $formula_sha) {
        $target_checksum = $formula_sha;
    }
    if (defined $formula_sha && defined $source_sha
        && $formula_sha ne $source_sha)
    {
        push @diagnostics,
            "$FORMULA: sha256 $formula_sha differs from "
          . "$RPM_SOURCE_SHA $source_sha";
    }
}

if ($mode eq 'write') {
    my $updated_source =
      expected_source_sha_content($target_version, $target_checksum);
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
elsif (defined $source_sha_text) {
    if (defined $target_checksum) {
        my ($updated, $errors, $mismatches) =
          transform_source_sha(
            $RPM_SOURCE_SHA, $source_sha_text,
            $target_version, $target_checksum
          );
        push @diagnostics, @{$errors}, @{$mismatches};
    }
    else {
        push @diagnostics,
          "$RPM_SOURCE_SHA: cannot determine expected source checksum";
    }
}

for my $relative (@editable_files) {
    my $text = $raw{$relative};
    next unless defined $text;

    my ($updated, $errors, $mismatches);
    if ($relative eq $RPM_STABLE) {
        ($updated, $errors, $mismatches) =
          transform_rpm_spec(
            $relative, $text, $target_version, $date, 0
          );
    }
    elsif ($relative eq $RPM_GIT) {
        ($updated, $errors, $mismatches) =
          transform_rpm_spec(
            $relative, $text, $target_version, $date, 1
          );
    }
    elsif ($relative eq $FORMULA) {
        if (!defined $target_checksum) {
            push @diagnostics,
              "$FORMULA: cannot determine expected source checksum";
            next;
        }
        ($updated, $errors, $mismatches) =
          transform_formula(
            $relative, $text, $target_version, $target_checksum
          );
    }
    elsif ($relative eq $OPENBSD_MAKEFILE) {
        ($updated, $errors, $mismatches) =
          transform_openbsd_makefile($relative, $text, $target_version);
    }
    elsif ($relative eq $I2PDCTL) {
        ($updated, $errors, $mismatches) =
          transform_i2pdctl($relative, $text, $target_version);
    }
    elsif ($relative =~ /\Aman\/(.+)\.1\z/x) {
        ($updated, $errors, $mismatches) =
          transform_man_page($relative, $text, $target_version);
    }
    else {
        next;
    }

    if ($mode eq 'write') {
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

if (defined $tap_arg) {
    my $tap_path = File::Spec->rel2abs($tap_arg);
    my $formula_path = tree_path($FORMULA);
    my $formula_real = -e $formula_path ? abs_path($formula_path) : undef;
    my $tap_real = -e $tap_path ? abs_path($tap_path) : undef;
    my $same_formula =
      defined $formula_real && defined $tap_real
      && $formula_real eq $tap_real;

    if (!$same_formula) {
        my ($tap_text, $tap_error) = read_raw($tap_path);
        if (defined $tap_error) {
            push @diagnostics, "$tap_path: $tap_error";
        }
        elsif (!defined $target_checksum) {
            push @diagnostics,
              "$tap_path: cannot determine expected source checksum";
        }
        else {
            my ($updated, $errors, $mismatches) =
              transform_formula(
                $tap_path, $tap_text, $target_version, $target_checksum
              );
            if ($mode eq 'write') {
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
}

if ($mode eq 'check') {
    my ($static_text, $static_error) = read_raw(tree_path($STATIC_SPEC));
    if (defined $static_error) {
        push @diagnostics, "$STATIC_SPEC: $static_error";
    }
    else {
        push @diagnostics,
          @{ check_static_spec($STATIC_SPEC, $static_text) };
    }

    my ($debian_text, $debian_error) =
      read_raw(tree_path($DEBIAN_CHANGELOG));
    if (defined $debian_error) {
        push @diagnostics, "$DEBIAN_CHANGELOG: $debian_error";
    }
    else {
        push @diagnostics,
          @{ check_debian_changelog(
                $DEBIAN_CHANGELOG, $debian_text, $target_version
              ) };
    }

    my $android_path = tree_path($ANDROID_BUILD_GRADLE);
    if (-e $android_path) {
        my ($android_text, $android_error) = read_raw($android_path);
        if (defined $android_error) {
            push @diagnostics, "$ANDROID_BUILD_GRADLE: $android_error";
        }
        else {
            push @diagnostics,
              @{ check_android_versions(
                    $ANDROID_BUILD_GRADLE,
                    $android_text,
                    $target_version
                  ) };
        }
    }
}

if ($mode eq 'check') {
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
    if ($entry->{exists} && defined $old && $old eq $entry->{new}) {
        push @summary, "unchanged $entry->{label}";
        next;
    }
    my $ok = eval {
        write_atomic($entry->{path}, $entry->{new});
        1;
    };
    if (!$ok) {
        my $error = $@ || 'unknown write failure';
        $error =~ s/\s+\z//x;
        problem_text($error);
        exit 1;
    }
    push @summary,
        ($entry->{exists} ? 'updated' : 'created') . " $entry->{label}";
}

print "update-packaging-metadata: target version $target_version\n";
print "  $_\n" for @summary;
print "  note: debian/changelog, Android version surfaces and "
  . "historical release documents are not rewritten\n";
exit 0;

=head1 NAME

update-packaging-metadata.pl - check or synchronize openi2pd packaging metadata

=head1 SYNOPSIS

    perl tools/scripts/update-packaging-metadata.pl [--check] [--tree ROOT]
    perl tools/scripts/update-packaging-metadata.pl --write --version X.Y.Z \
        --source-sha256 HEX [--changelog-date "Day Mon DD YYYY"] \
        [--tap-formula PATH] [--tree ROOT]

=head1 DESCRIPTION

The default C<--check> mode reads the tree without modifying it. It parses
F<libi2pd/version.h> with the same strict product-triple contract as
F<build/cmake_modules/Version.cmake>, then checks the RPM specs and checksum
manifest, Homebrew formula, optional tap formula, OpenBSD port tag, four
canonical manual pages, F<i2pdctl> version, static RPM template, Debian
changelog first entry and Android version fields when F<android/app/build.gradle>
exists.

C<--write> requires both C<--version> and C<--source-sha256>. It computes every
new file body in memory, validates required patterns before touching the
filesystem, and then atomically replaces only changed files using a temporary
file in the same directory and rename. Existing file permissions are
preserved. It updates only C<MAJOR>/C<MINOR>/C<MICRO> in F<version.h>; the
product patch and I2P wire-version lines are left untouched.

RPM changelog entries are prepended only when the first entry does not already
record the target release. Existing changelog entries remain byte-for-byte
intact. The checksum must be supplied by the caller from the published source
asset; the script never downloads or invents one.

The script deliberately does not rewrite F<debian/changelog>,
F<android/app/build.gradle>, F<CHANGELOG.md>, F<RELEASE.md>, historical
release-readiness registers or release assets. Check mode reports Debian and
Android mismatches; write mode prints a reminder to update them separately.

=head1 OUTPUT AND EXIT STATUS

Check success and write summaries go to STDOUT. Diagnostics go to STDERR.
Exit status 0 means check success or a completed write; 1 means a metadata
mismatch, validation failure or file operation failure; 2 means invalid
command-line usage or a malformed option value.

=head1 DEPENDENCIES

Core Perl 5.16 modules only: Cwd, File::Basename, File::Spec, File::Temp,
FindBin and Getopt::Long. No CPAN downloads, shell invocation, network access,
compiler or package manager is used.

=head1 PORTABILITY

The script uses only lexical file handles, portable path handling and
F<File::Temp> same-directory temporary files. It is designed to run on the
OpenBSD base interpreter and on Linux distribution Perl.

=cut
