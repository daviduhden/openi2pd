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

use Errno      qw(EINTR);
use File::Basename qw(dirname);
use File::Path     qw(make_path);
use File::Spec;
use File::Temp qw(tempdir tempfile);
use FindBin    qw($Bin);
use IPC::Open3 qw(open3);
use Test::More;

my $script = File::Spec->rel2abs(
    File::Spec->catfile($Bin, File::Spec->updir, 'scripts',
        'update-packaging-metadata.pl')
);
my $temporary = tempdir(CLEANUP => 1);

my $SAMPLE_VERSION = '1.2.3';
my $NEW_VERSION    = '1.2.4';
my $SAMPLE_SHA     = '0123456789abcdef' x 4;
my $NEW_SHA        = 'fedcba9876543210' x 4;
my $DATE           = 'Fri Jan 10 2025';

sub write_file {
    my ($path, $contents) = @_;
    make_path(dirname($path));
    open my $handle, '>:raw', $path or die "open $path: $!\n";
    print {$handle} $contents or die "write $path: $!\n";
    close $handle or die "close $path: $!\n";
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
    my ($out_handle, $out_path) =
      tempfile('metadata-out-XXXXXX', DIR => $temporary);
    my ($err_handle, $err_path) =
      tempfile('metadata-err-XXXXXX', DIR => $temporary);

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
    return ($code, $out, $err);
}

sub make_formula {
    my ($version, $checksum, $marker) = @_;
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

sub make_fixture {
    my ($version, $checksum) = @_;
    my $tree = tempdir(DIR => $temporary);
    my $tap_root = tempdir(DIR => $temporary);
    my $tap_path =
      File::Spec->catfile($tap_root, 'Formula', 'openi2pd.rb');
    my ($major, $minor, $micro) = split /\./, $version, 3;
    my $android_base = $major * 1_000_000 + $minor * 10_000 + $micro * 100;

    my $formula = make_formula($version, $checksum, 'fixture');
    my $tap_formula = make_formula($version, $checksum, 'tap copy');
    write_file("$tree/contrib/homebrew/Formula/openi2pd.rb", $formula);
    write_file($tap_path, $tap_formula);

    write_file("$tree/libi2pd/version.h", <<"HEADER");
#ifndef _VERSION_H_
#define _VERSION_H_
#define I2PD_VERSION_MAJOR $major
#define I2PD_VERSION_MINOR $minor
#define I2PD_VERSION_MICRO $micro
#define I2PD_VERSION_PATCH 7
#define I2PD_VERSION MAKE_VERSION (I2PD_VERSION_MAJOR, I2PD_VERSION_MINOR, I2PD_VERSION_MICRO)
#define I2P_VERSION_MAJOR 0
#define I2P_VERSION_MINOR 9
#define I2P_VERSION_MICRO 70
#endif
HEADER

    write_file("$tree/contrib/rpm/i2pd.spec", <<"SPEC");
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

    write_file("$tree/contrib/rpm/i2pd-git.spec", <<"GITSPEC");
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

    write_file("$tree/contrib/rpm/source.sha256",
        "$checksum  openi2pd-$version-source.tar.gz\n");

    write_file("$tree/contrib/openbsd/port/Makefile", <<"PORT");
GH_ACCOUNT = daviduhden
GH_PROJECT = openi2pd
GH_TAGNAME = v$version
DISTNAME = openi2pd-\${GH_TAGNAME:S/^v//}
PORT

    for my $page (qw(i2pd i2pd-tui i2pdctl openi2pd-tools)) {
        (my $upper = uc $page) =~ s/[^A-Z0-9]/_/gx;
        write_file("$tree/man/$page.1", <<"MAN");
.\\" fixture
.Dd January 8, 2025
.Dt $upper 1
.Os openi2pd $version
.Sh NAME
.Nm $page
MAN
    }
    write_file("$tree/man/keygen.1", ".so man1/openi2pd-tools.1\n");

    write_file("$tree/tools/scripts/i2pdctl", <<"CTL");
#!/usr/bin/env perl
use strict;
use warnings;
my \$VERSION = '$version';
CTL

    write_file("$tree/debian/changelog", <<"CHANGELOG");
i2pd ($version-1) unstable; urgency=medium

  * Fixture release.

 -- openi2pd maintainers <daviduhden\@users.noreply.github.com>  Wed, 08 Jan 2025 00:00:00 +0000

i2pd (0.9.0-1) unstable; urgency=medium

  * Historical fixture.

 -- openi2pd maintainers <daviduhden\@users.noreply.github.com>  Tue, 07 Jan 2025 00:00:00 +0000
CHANGELOG

    write_file("$tree/android/app/build.gradle", <<"GRADLE");
android {
    defaultConfig {
        versionCode $android_base
        versionName "$version"
    }
}
def i2pdBaseVersionCode = $android_base
GRADLE

    write_file("$tree/contrib/static/i2pd.spec", <<'STATIC');
Name: i2pd
Version:        %{ver}
Release:        %{rel}
STATIC

    write_file("$tree/CHANGELOG.md", "historical-changelog-marker\n");
    write_file("$tree/docs/release/1.2.3-readiness.md",
        "historical-release-marker\n");
    write_file("$tree/contrib/static/unrelated.txt",
        "unrelated-static-marker\n");

    return {
        tree => $tree,
        tap  => $tap_path,
    };
}

my ($code, $out, $err);

# Help and argument contracts.
($code, $out, $err) = invoke('--help');
is($code, 0, '--help exits 0');
like($out, qr/update-packaging-metadata[.]pl/x, '--help prints usage to stdout');
is($err, '', '--help writes no stderr');

($code, $out, $err) = invoke('--definitely-unknown');
is($code, 2, 'unknown option exits 2');
is($out, '', 'unknown option prints no stdout');
like($err, qr/invalid arguments/, 'unknown option reports stderr usage');

($code, $out, $err) =
  invoke('--check', '--tree', $temporary, '--version', '1.2');
is($code, 2, 'malformed --version exits 2');
like($err, qr/--version/x, 'malformed version diagnostic names option');

($code, $out, $err) =
  invoke('--check', '--tree', $temporary, '--source-sha256', 'not-hex');
is($code, 2, 'malformed checksum exits 2');
like($err, qr/--source-sha256/x, 'malformed checksum diagnostic names option');

my $first = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $first_formula = "$first->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $first_rpm     = "$first->{tree}/contrib/rpm/i2pd.spec";
my $first_header  = "$first->{tree}/libi2pd/version.h";

($code, $out, $err) =
  invoke('--write', '--tree', $first->{tree});
is($code, 2, '--write without required operands exits 2');
like($err, qr/--write requires --version/, 'missing write version reported');

($code, $out, $err) =
  invoke('--check', '--tree', "$temporary/missing-tree");
is($code, 2, 'missing tree exits 2');

($code, $out, $err) =
  invoke('--check', '--tree', $first->{tree});
is($code, 0, 'consistency check succeeds on matching fixture');
like($out, qr/consistent/x, 'check prints consistency summary');
is($err, '', 'successful check writes no diagnostics');

my $snapshot_formula = read_file($first_formula);
my $snapshot_rpm     = read_file($first_rpm);
my $snapshot_header  = read_file($first_header);
my $snapshot_tap     = read_file($first->{tap});
($code, $out, $err) = invoke(
    '--check', '--tree', $first->{tree},
    '--version', $SAMPLE_VERSION,
    '--source-sha256', $SAMPLE_SHA,
    '--tap-formula', $first->{tap}
);
is($code, 0, 'check accepts matching version, checksum and tap formula');
is($err, '', 'matching check emits no stderr');
is(read_file($first_formula), $snapshot_formula,
    'check leaves formula unchanged');
is(read_file($first_rpm), $snapshot_rpm, 'check leaves RPM spec unchanged');
is(read_file($first_header), $snapshot_header,
    'check leaves version header unchanged');
is(read_file($first->{tap}), $snapshot_tap,
    'check leaves tap formula unchanged');

($code, $out, $err) = invoke(
    '--check', '--tree', $first->{tree},
    '--version', '9.9.9'
);
is($code, 1, 'version mismatch exits 1');
like($err, qr/libi2pd\/version[.]h/x,
    'version mismatch diagnostic names version header');
is(read_file($first_header), $snapshot_header,
    'mismatched check leaves version header unchanged');

($code, $out, $err) = invoke(
    '--check', '--tree', $first->{tree},
    '--source-sha256', $NEW_SHA
);
is($code, 1, 'checksum mismatch exits 1');
like($err, qr/contrib\/homebrew\/Formula\/openi2pd[.]rb/x,
    'checksum mismatch diagnostic names formula');
like($err, qr/contrib\/rpm\/source[.]sha256/x,
    'checksum mismatch diagnostic names checksum file');
is(read_file($first_formula), $snapshot_formula,
    'checksum mismatch check leaves formula unchanged');

my $formula_mismatch = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $formula_mismatch_path =
  "$formula_mismatch->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $changed_formula =
  make_formula($SAMPLE_VERSION, $NEW_SHA, 'fixture');
write_file($formula_mismatch_path, $changed_formula);
($code, $out, $err) = invoke(
    '--check', '--tree', $formula_mismatch->{tree}
);
is($code, 1, 'formula checksum mismatch exits 1');
like($err, qr/contrib\/homebrew\/Formula\/openi2pd[.]rb/x,
    'formula mismatch names formula');
like($err, qr/sha256 is/, 'formula mismatch explains checksum value');
is(read_file($formula_mismatch_path), $changed_formula,
    'formula mismatch check does not mutate the old formula');

my $tap_mismatch = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $tap_mismatch_path = $tap_mismatch->{tap};
my $changed_tap = make_formula($NEW_VERSION, $SAMPLE_SHA, 'tap copy');
write_file($tap_mismatch_path, $changed_tap);
($code, $out, $err) = invoke(
    '--check', '--tree', $tap_mismatch->{tree},
    '--tap-formula', $tap_mismatch_path
);
is($code, 1, 'tap formula mismatch exits 1');
like($err, qr/openi2pd[.]rb/x, 'tap mismatch names formula path');
is(read_file($tap_mismatch_path), $changed_tap,
    'tap mismatch check leaves tap formula unchanged');

my $strict_header = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $strict_header_path = "$strict_header->{tree}/libi2pd/version.h";
my $strict_text = read_file($strict_header_path);
$strict_text =~ s/^#define I2PD_VERSION_MINOR 2$/#define I2PD_VERSION_MINOR 02/m;
write_file($strict_header_path, $strict_text);
($code, $out, $err) = invoke(
    '--check', '--tree', $strict_header->{tree}
);
is($code, 1, 'leading-zero version header exits 1');
like($err, qr/libi2pd\/version[.]h/x,
    'strict header failure names version header');

my $duplicate_header = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $duplicate_header_path = "$duplicate_header->{tree}/libi2pd/version.h";
my $duplicate_text = read_file($duplicate_header_path);
$duplicate_text .= "#define I2PD_VERSION_MAJOR 1\n";
write_file($duplicate_header_path, $duplicate_text);
($code, $out, $err) = invoke(
    '--check', '--tree', $duplicate_header->{tree}
);
is($code, 1, 'duplicate version header declaration exits 1');
like($err, qr/duplicate product MAJOR/,
    'duplicate header diagnostic identifies field');

my $metadata_mismatch = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $debian_path = "$metadata_mismatch->{tree}/debian/changelog";
my $debian_text = read_file($debian_path);
$debian_text =~ s/\Ai2pd \(1[.]2[.]3-1\)/i2pd (9.9.9-1)/;
write_file($debian_path, $debian_text);
my $android_path = "$metadata_mismatch->{tree}/android/app/build.gradle";
my $android_text = read_file($android_path);
$android_text =~ s/versionName "1[.]2[.]3"/versionName "9.9.9"/;
write_file($android_path, $android_text);
($code, $out, $err) = invoke(
    '--check', '--tree', $metadata_mismatch->{tree}
);
is($code, 1, 'check reports Debian and Android version mismatches');
like($err, qr/debian\/changelog/x, 'Debian mismatch is diagnosed');
like($err, qr/android\/app\/build[.]gradle/x,
    'Android mismatch is diagnosed');

# Write path: create a missing source.sha256 and update the tap copy.
my $write_fixture = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $write_tree = $write_fixture->{tree};
my $write_tap  = $write_fixture->{tap};
my $write_formula = "$write_tree/contrib/homebrew/Formula/openi2pd.rb";
my $write_rpm = "$write_tree/contrib/rpm/i2pd.spec";
my $write_git_rpm = "$write_tree/contrib/rpm/i2pd-git.spec";
my $write_source_sha = "$write_tree/contrib/rpm/source.sha256";
my $write_openbsd = "$write_tree/contrib/openbsd/port/Makefile";
my $write_ctl = "$write_tree/tools/scripts/i2pdctl";
my $write_header = "$write_tree/libi2pd/version.h";
my $static_path = "$write_tree/contrib/static/i2pd.spec";
my $unrelated_doc = "$write_tree/docs/release/1.2.3-readiness.md";
my $unrelated_changelog = "$write_tree/CHANGELOG.md";
my $alias_man = "$write_tree/man/keygen.1";

my $static_before = read_file($static_path);
my $debian_before = read_file($debian_path = "$write_tree/debian/changelog");
my $android_before =
  read_file($android_path = "$write_tree/android/app/build.gradle");
my $doc_before = read_file($unrelated_doc);
my $changelog_before = read_file($unrelated_changelog);
my $alias_before = read_file($alias_man);

unlink $write_source_sha or die "remove source.sha256: $!\n";
if ($^O ne 'MSWin32') {
    chmod 0640, $write_formula or die "chmod formula fixture: $!\n";
}

($code, $out, $err) = invoke(
    '--write', '--tree', $write_tree,
    '--version', $NEW_VERSION,
    '--source-sha256', $NEW_SHA,
    '--changelog-date', $DATE,
    '--tap-formula', $write_tap
);
is($code, 0, 'write succeeds on valid fixture');
is($err, '', 'write success emits no stderr');
like($out, qr/target version 1[.]2[.]4/, 'write prints summary');

my $new_header = read_file($write_header);
like($new_header, qr/^#define I2PD_VERSION_MAJOR 1$/m, 'major updated');
like($new_header, qr/^#define I2PD_VERSION_MINOR 2$/m, 'minor updated');
like($new_header, qr/^#define I2PD_VERSION_MICRO 4$/m, 'micro updated');
like($new_header, qr/^#define I2PD_VERSION_PATCH 7$/m,
    'product patch line untouched');
like($new_header, qr/^#define I2P_VERSION_MICRO 70$/m,
    'I2P wire version untouched');
unlike($new_header, qr/1[.]2[.]3/x, 'old product version removed from header');

my $new_rpm = read_file($write_rpm);
like($new_rpm, qr/^Version:[ \t]+1[.]2[.]4$/m, 'RPM version updated');
like($new_rpm,
    qr{^Source0:\s+https://github\.com/daviduhden/openi2pd/releases/download/v%\{version\}/openi2pd-%\{version\}-source\.tar\.gz$}mx,
    'RPM Source0 uses release source template');
like($new_rpm,
    qr/^\* Fri Jan 10 2025 openi2pd maintainers <daviduhden\@users\.noreply\.github\.com> - 1[.]2[.]4-1$/m,
    'RPM changelog prepends the dated release entry');
like($new_rpm, qr/^- Release 1[.]2[.]4[.]$/m,
    'RPM changelog entry records release');
like($new_rpm,
    qr/^\* Wed Jan 08 2025 .* - 1[.]2[.]3-1$/m,
    'RPM retains previous release header');
like($new_rpm, qr/^- Historical fixture entry[.]$/m,
    'RPM retains historical changelog body');
like($new_rpm, qr/^\* Tue Jan 07 2025 .* - 0[.]9[.]0-1$/m,
    'RPM retains oldest changelog entry');

my $new_git_rpm = read_file($write_git_rpm);
like($new_git_rpm, qr/^Version:[ \t]+1[.]2[.]4$/m,
    'git RPM version updated');
like($new_git_rpm,
    qr{^Source0:\s+https://github\.com/daviduhden/openi2pd/archive/%\{git_hash\}/openi2pd-%\{git_hash\}\.tar\.gz$}mx,
    'git RPM Source0 keeps main SHA template');
like($new_git_rpm, qr/1[.]2[.]4-1$/m,
    'git RPM changelog includes target release');

is(read_file($write_source_sha),
    "$NEW_SHA  openi2pd-1.2.4-source.tar.gz\n",
    'write creates source.sha256 with supplied checksum');

my $new_formula = read_file($write_formula);
like($new_formula,
    qr{url "https://github\.com/daviduhden/openi2pd/releases/download/v1\.2\.4/openi2pd-1\.2\.4-source\.tar\.gz"},
    'formula URL updated');
like($new_formula, qr/sha256 "\Q$NEW_SHA\E"/, 'formula checksum updated');
like($new_formula, qr/version "1[.]2[.]4"/, 'optional formula version updated');

my $new_tap = read_file($write_tap);
is($new_tap, make_formula($NEW_VERSION, $NEW_SHA, 'tap copy'),
    'tap formula updated to the same release');

like(read_file($write_openbsd),
    qr/^GH_TAGNAME = v1[.]2[.]4$/m, 'OpenBSD tag updated');

for my $page (qw(i2pd i2pd-tui i2pdctl openi2pd-tools)) {
    my $manual = read_file("$write_tree/man/$page.1");
    like($manual, qr/^\.Os openi2pd 1[.]2[.]4$/m, "$page manual updated");
    like($manual, qr/^\.Dd January 8, 2025$/m, "$page .Dd preserved");
}

like(read_file($write_ctl), qr/^my \$VERSION = '1[.]2[.]4';$/m,
    'i2pdctl version updated');
is(read_file($static_path), $static_before, 'static spec unchanged');
is(read_file("$write_tree/debian/changelog"), $debian_before,
    'Debian changelog unchanged by write');
is(read_file("$write_tree/android/app/build.gradle"), $android_before,
    'Android build version unchanged by write');
is(read_file($unrelated_doc), $doc_before,
    'historical release readiness untouched');
is(read_file($unrelated_changelog), $changelog_before,
    'CHANGELOG untouched');
is(read_file($alias_man), $alias_before, 'man alias untouched');
is(read_file("$write_tree/contrib/static/unrelated.txt"),
    "unrelated-static-marker\n", 'unrelated file untouched');

SKIP: {
    skip 'mode preservation requires POSIX', 1 if $^O eq 'MSWin32';
    my @info = stat $write_formula;
    is($info[2] & 0777, 0640, 'write preserves existing file permissions');
}

my @updated_files = (
    $write_header, $write_rpm, $write_git_rpm, $write_source_sha,
    $write_formula, $write_tap, $write_openbsd,
    (map { "$write_tree/man/$_.1" } qw(i2pd i2pd-tui i2pdctl openi2pd-tools)),
    $write_ctl,
);
my %after_first = map { $_ => read_file($_) } @updated_files;
my $rpm_entry_count = () = $new_rpm =~ /\* Fri Jan 10 2025 .* - 1[.]2[.]4-1$/mg;
is($rpm_entry_count, 1, 'new RPM changelog entry appears once');

($code, $out, $err) = invoke(
    '--write', '--tree', $write_tree,
    '--version', $NEW_VERSION,
    '--source-sha256', $NEW_SHA,
    '--changelog-date', $DATE,
    '--tap-formula', $write_tap
);
is($code, 0, 'second write is idempotent');
is($err, '', 'second write emits no stderr');
for my $path (@updated_files) {
    is(read_file($path), $after_first{$path},
        "second write leaves $path unchanged");
}
my $new_rpm_again = read_file($write_rpm);
my $again_count =
  () = $new_rpm_again =~ /\* Fri Jan 10 2025 .* - 1[.]2[.]4-1$/mg;
is($again_count, 1, 'second write does not duplicate changelog entry');

# Optional formula version line absent: check passes, write omits it.
my $no_version = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $no_version_formula =
  "$no_version->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $no_version_text = read_file($no_version_formula);
$no_version_text =~ s/^  version "[^"]+"\n//m;
write_file($no_version_formula, $no_version_text);
my $no_version_tap = read_file($no_version->{tap});
$no_version_tap =~ s/^  version "[^"]+"\n//m;
write_file($no_version->{tap}, $no_version_tap);
($code, $out, $err) = invoke(
    '--check', '--tree', $no_version->{tree},
    '--tap-formula', $no_version->{tap}
);
is($code, 0, 'formula without explicit version passes check');
($code, $out, $err) = invoke(
    '--write', '--tree', $no_version->{tree},
    '--version', $NEW_VERSION,
    '--source-sha256', $NEW_SHA,
    '--changelog-date', $DATE,
    '--tap-formula', $no_version->{tap}
);
is($code, 0, 'formula without version line writes cleanly');
my $written_no_version = read_file($no_version_formula);
like($written_no_version, qr/v1[.]2[.]4\/openi2pd-1[.]2[.]4-source/x,
    'formula without version line updates URL');
unlike($written_no_version, qr/^  version "/m,
    'write does not add a version line');

# Invalid operands reject without modifying the fixture.
my $reject = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $reject_header = "$reject->{tree}/libi2pd/version.h";
my $reject_formula = "$reject->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $reject_header_before = read_file($reject_header);
my $reject_formula_before = read_file($reject_formula);
($code, $out, $err) = invoke(
    '--write', '--tree', $reject->{tree},
    '--version', $NEW_VERSION, '--source-sha256', 'abc'
);
is($code, 2, 'invalid checksum is rejected with usage status');
($code, $out, $err) = invoke(
    '--write', '--tree', $reject->{tree},
    '--version', '1.2', '--source-sha256', $NEW_SHA
);
is($code, 2, 'invalid version is rejected with usage status');
($code, $out, $err) = invoke(
    '--write', '--tree', $reject->{tree},
    '--version', $NEW_VERSION, '--source-sha256', $NEW_SHA,
    '--changelog-date', 'tomorrow'
);
is($code, 2, 'invalid changelog date is rejected');
is(read_file($reject_header), $reject_header_before,
    'rejected writes leave version header unchanged');
is(read_file($reject_formula), $reject_formula_before,
    'rejected writes leave formula unchanged');

# Structural validation must fail before any file is written.
my $validate = make_fixture($SAMPLE_VERSION, $SAMPLE_SHA);
my $validate_formula =
  "$validate->{tree}/contrib/homebrew/Formula/openi2pd.rb";
my $validate_header = "$validate->{tree}/libi2pd/version.h";
my $validate_header_before = read_file($validate_header);
my $broken_formula = read_file($validate_formula);
$broken_formula =~ s/^  sha256 "[0-9a-f]+"\n//m;
write_file($validate_formula, $broken_formula);
($code, $out, $err) = invoke(
    '--write', '--tree', $validate->{tree},
    '--version', $NEW_VERSION,
    '--source-sha256', $NEW_SHA,
    '--changelog-date', $DATE
);
is($code, 1, 'write rejects structurally invalid formula');
like($err, qr/sha256/x, 'structural diagnostic names missing formula field');
is(read_file($validate_header), $validate_header_before,
    'failed validation does not write earlier files');
is(read_file($validate_formula), $broken_formula,
    'failed validation leaves invalid formula unchanged');

done_testing();

=head1 NAME

update-packaging-metadata.t - static fixture regressions for packaging metadata

=head1 SYNOPSIS

    prove -v tools/tests/update-packaging-metadata.t

=head1 DESCRIPTION

Creates temporary repository fixtures and invokes
F<tools/scripts/update-packaging-metadata.pl> with the current Perl
interpreter. Covers help/usage exits, matching checks, version/checksum/formula
mismatches, strict F<version.h> parsing, read-only check behavior, complete
write updates, tap formula synchronization, changelog preservation and
idempotence, optional formula version lines, permissions, invalid operands and
pre-write validation.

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
