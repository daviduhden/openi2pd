#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: validate branding.
#
# Check the full branding inventory, then isolate desktop metadata
# regressions in a temporary tree. No artwork is copied or rewritten.
#

use strict;
use warnings;
use 5.016;

use Carp       qw(croak);
use Errno      qw(EINTR);
use File::Path qw(make_path);
use File::Spec;
use File::Temp qw(tempdir);
use FindBin    qw($Bin);
use IPC::Open3 qw(open3);
use Test::More;

my $script = File::Spec->catfile( $Bin, File::Spec->updir, 'scripts',
    'validate-branding.pl' );
ok( -f $script, 'validate-branding.pl exists' );

sub capture_validator {
    my @arguments = @_;
    my $pid = open3( my $input, my $output, undef, $^X, $script, @arguments );
    close $input or croak "close validator input: $!";
    binmode $output, ':raw' or croak "set validator output mode: $!";
    local $/ = undef;
    my $text = <$output> // '';
    close $output or croak "close validator output: $!";
    my $waited;
    do { $waited = waitpid( $pid, 0 ); } while $waited < 0 && $! == EINTR;
    croak 'cannot reap validator' unless $waited == $pid;
    # Keep the complete wait word so a signal cannot pass as success.
    return ( $?, $text );
}

my ( $status, $output ) = capture_validator();
is( $status, 0, 'full validator exits successfully' );
like( $output, qr/ branding\ validation\ passed /x, 'validator reports success' );

my $root = File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir );
my $tmp = tempdir( CLEANUP => 1 );
my $desktop = 'contrib/openi2pd.desktop';
my $installer = 'build/win_installer.iss';
my %source;

sub write_fixture {
    my ( $rel, $text ) = @_;
    my $path = File::Spec->catfile( $tmp, split m{/}x, $rel );
    open my $fh, '>:raw', $path or croak "open $rel: $!";
    print {$fh} $text or croak "write $rel: $!";
    close $fh or croak "close $rel: $!";
    return;
}

for my $rel ( $desktop, $installer, 'Win32/Resource.rc', 'Win32/Resource.rc2' ) {
    my ( $dir, $file ) = split m{/}x, $rel;
    make_path( File::Spec->catdir( $tmp, $dir ) );
    my $path = File::Spec->catfile( $root, $dir, $file );
    open my $fh, '<:raw', $path or croak "open $rel: $!";
    local $/ = undef;
    $source{$rel} = <$fh>;
    close $fh or croak "close $rel: $!";
    write_fixture( $rel, $source{$rel} );
}
( $status, $output ) = capture_validator( '--launchers-only', $tmp );
is( $status, 0, 'launcher metadata can be checked without copying artwork' );
like( $output, qr/launcher\ validation\ passed/x, 'narrow scope is explicit' );

for my $case (
    [ $desktop, 'Exec=i2pd-tui', 'Exec=i2pd', 'desktop Exec' ],
    [ $desktop, 'Terminal=true', 'Terminal=false', 'desktop Terminal' ],
    [ $desktop, 'Name[es]=', '#Name[es]=', 'desktop Name[es]' ],
    [ $desktop, 'Comment[ru]=', '#Comment[ru]=', 'desktop Comment[ru]' ],
    [ $desktop, 'Name[zh_CN]=', 'Name[zh]=', 'unscoped Chinese Name' ],
    [ $desktop, 'Keywords[zh_SG]=I2P;', 'Keywords[zh_SG]=', 'desktop Keywords[zh_SG]' ],
    [ $desktop, 'Icon=openi2pd', "Icon=other\nIcon=openi2pd", 'duplicate Icon' ],
    [ $desktop, 'Icon=openi2pd', "Icon=\xff", 'invalid UTF-8' ],
    [ $desktop, 'Icon=openi2pd', "Icon=\xED\xA0\x80", 'invalid UTF-8' ],
    [ $desktop, 'Name[es]=', "Name[es]=\xE2\x80\xAE", "control character in $desktop" ],
    [ $installer, 'ru.ConsoleHint=', "ru.ConsoleHint=\xD8\x9C", "control character in $installer" ],
    [ $installer, 'AppID={{09F80FCB', 'AppID={{19F80FCB', 'installer AppID' ],
    [ $installer, 'DefaultDirName={pf}\Open I2Pd', 'DefaultDirName={pf}\openi2pd',
        'installer DefaultDirName' ],
    [ $installer, 'DefaultGroupName=openi2pd', 'DefaultGroupName=i2pd',
        'installer DefaultGroupName' ],
    [ $installer, 'OutputBaseFilename=setup_open-i2pd_v', 'OutputBaseFilename=setup_openi2pd_v',
        'installer OutputBaseFilename' ],
    [ $installer, '#define I2Pd_AppName "openi2pd"', '#define I2Pd_AppName "i2pd"',
        'installer product name' ],
    [ $installer, 'UninstallDisplayIcon={app}\i2pd.exe', 'UninstallDisplayIcon={app}\other.exe',
        'installer UninstallDisplayIcon' ],
    [ $installer, 'Name: "en"', 'Name: "es"', 'installer English fallback' ],
    [ $installer, '#if PREPROCVER >= 0x06030000', '#if 1', 'installer UTF-8 guard' ],
    [ $installer, 'SetupIconFile=..\Win32\openi2pd.ico', 'SetupIconFile=other.ico',
        'installer icon' ],
    [ $installer, 'Parameters: """{app}\openi2pd.chm"""', 'Parameters: "other.chm"',
        'manual shortcut target' ],
    [ $installer, 'compiler:Languages\Russian.isl', 'compiler:Default.isl',
        'installer language ru' ],
    [ $installer, '#ifdef I2Pd_ChineseSimplified', '#ifdef I2Pd_Spanish',
        'installer language guard zhHans' ],
    [ $installer, '#ifexist AddBackslash(CompilerPath) + "Languages\Spanish.isl"',
        '#if 1', 'installer language guard es' ],
    [ $installer, 'zhHans.ManualHint=', ';zhHans.ManualHint=', 'installer zhHans.ManualHint' ],
    [ $installer, '{cm:ConsoleHint}', '{cm:RouterHint}', 'openi2pd TUI shortcut' ],
    [ $installer, 'Filename: "{app}\i2pd-tui.exe"', 'Filename: "{app}\i2pd.exe"',
        'openi2pd TUI shortcut' ],
    [ $installer, 'Comment: "{cm:ConsoleHint}"',
        'Comment: "{cm:ConsoleHint}"; Parameters: "--service"',
        'openi2pd TUI shortcut arguments' ],
    [ $installer, 'IconFilename: "{app}\i2pd.exe"', 'IconFilename: "other.exe"',
        'TUI shortcut icon' ],
    [ 'Win32/Resource.rc', 'openi2pd.ico', 'other.ico', 'Windows application icon' ],
    [ 'Win32/Resource.rc2', '"ProductName", "openi2pd"', '"ProductName", "i2pd"',
        'Windows product name' ],
  )
{
    my ( $rel, $old, $new, $diagnostic ) = @$case;
    my $text = $source{$rel};
    croak "stale fixture: $old" unless $text =~ s/\Q$old\E/$new/x;
    write_fixture( $rel, $text );
    ( $status, $output ) = capture_validator( '--launchers-only', $tmp );
    is( $status, 1 << 8, "reject $diagnostic" );
    like( $output, qr/launcher:\s+\Q$diagnostic\E/x, "identify $diagnostic" );
    write_fixture( $rel, $source{$rel} );
}

done_testing();
