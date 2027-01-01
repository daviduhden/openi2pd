#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: validate branding.
#
# Check the full branding inventory, isolate desktop metadata regressions
# in a temporary tree, then copy assets into a disposable full fixture to
# exercise negative SVG, token, CSS and mirror cases. Repository artwork is
# never modified.
#

use strict;
use warnings;
use 5.016;

use Carp       qw(croak);
use Errno      qw(EINTR);
use File::Copy ();
use File::Find ();
use File::Path qw(make_path);
use File::Spec;
use File::Temp qw(tempdir);
use FindBin    qw($Bin);
use IO::Select ();
use IPC::Open3 qw(open3);
use Symbol qw(gensym);
use Test::More;

my $script = File::Spec->catfile( $Bin, File::Spec->updir, 'scripts',
    'validate-branding.pl' );
ok( -f $script, 'validate-branding.pl exists' );

sub capture_validator {
    my @arguments = @_;
    my $input  = gensym;
    my $output = gensym;
    my $error  = gensym;
    my $pid    = open3( $input, $output, $error, $^X, $script, @arguments );
    close $input or croak "close validator input: $!";
    binmode $output, ':raw' or croak "set validator output mode: $!";
    binmode $error,  ':raw' or croak "set validator error mode: $!";
    my $out_fd = fileno($output);
    my $err_fd = fileno($error);
    my $selector = IO::Select->new( $output, $error );
    my %buffer = (
        $out_fd => '',
        $err_fd => '',
    );
    while ( $selector->count ) {
        for my $handle ( $selector->can_read ) {
            my $fd = fileno($handle);
            my $count = sysread( $handle, my $chunk, 8192 );
            if ( !defined $count ) {
                next if $! == EINTR;
                croak "read validator output: $!";
            }
            if ( $count == 0 ) {
                $selector->remove($handle);
                close $handle or croak "close validator handle: $!";
                next;
            }
            $buffer{$fd} .= $chunk;
        }
    }
    my $text = $buffer{$out_fd} . $buffer{$err_fd};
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

sub write_full {
    my ( $rel, $text ) = @_;
    my $path = File::Spec->catfile( $tmp, split m{/}x, $rel );
    my ($dir) = $path =~ m{^(.*)/[^/]+$}x;
    make_path($dir) if defined $dir;
    open my $fh, '>:raw', $path or croak "open $rel: $!";
    print {$fh} $text or croak "write $rel: $!";
    close $fh or croak "close $rel: $!";
    return;
}

sub read_full {
    my ($rel) = @_;
    my $path = File::Spec->catfile( $tmp, split m{/}x, $rel );
    open my $fh, '<:raw', $path or croak "open $rel: $!";
    local $/ = undef;
    my $text = <$fh> // '';
    close $fh or croak "close $rel: $!";
    return $text;
}

sub copy_tree {
    my ($rel) = @_;
    my $src = File::Spec->catdir( $root, split m{/}x, $rel );
    return unless -d $src;
    File::Find::find(
        {   no_chdir => 1,
            wanted   => sub {
                my $path = $File::Find::name;
                my $rel_path = File::Spec->abs2rel( $path, $root );
                my $dest =
                  File::Spec->catfile( $tmp, split m{/}x, $rel_path );
                if ( -d $path ) {
                    make_path($dest);
                }
                elsif ( -f $path ) {
                    my ($dir) = $dest =~ m{^(.*)/[^/]+$}x;
                    make_path($dir) if defined $dir;
                    File::Copy::copy( $path, $dest )
                      or croak "copy $rel_path: $!";
                }
            }
        },
        $src
    );
    return;
}

for my $rel (
    $desktop, $installer, 'Win32/Resource.rc', 'Win32/Resource.rc2',
    'Win32/ResourceTui.rc2', 'Win32/ResourceMail.rc2', 'Win32/ResourceIrc.rc2'
  )
{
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
    [ $desktop, 'Name=OpenI2Pd TUI', 'Name=openi2pd TUI', 'desktop Name' ],
    [ $desktop, 'Name[es]=', '#Name[es]=', 'desktop Name[es]' ],
    [ $desktop, 'Comment[ru]=', '#Comment[ru]=', 'desktop Comment[ru]' ],
    [ $desktop, 'Comment=Monitor and control the running OpenI2Pd router',
        'Comment=Monitor and control the running openi2pd router',
        'desktop Comment' ],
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
    [ $installer, 'DefaultGroupName=OpenI2Pd', 'DefaultGroupName=i2pd',
        'installer DefaultGroupName' ],
    [ $installer, 'OutputBaseFilename=setup_open-i2pd_v', 'OutputBaseFilename=setup_openi2pd_v',
        'installer OutputBaseFilename' ],
    [ $installer, '#define I2Pd_AppName "OpenI2Pd"', '#define I2Pd_AppName "i2pd"',
        'installer product name' ],
    [ $installer, '#define I2Pd_Publisher "OpenI2Pd contributors"',
        '#define I2Pd_Publisher "i2pd contributors"', 'installer publisher' ],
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
    [ $installer, 'es.IrcHint=', ';es.IrcHint=', 'installer es.IrcHint' ],
    [ $installer, 'independiente de OpenI2Pd', 'independiente de',
        'installer es.MailHint' ],
    [ $installer, 'Open the standalone OpenI2Pd mail client',
        'Open the standalone mail client', 'installer en.MailHint' ],
    [ $installer, '{cm:ConsoleHint}', '{cm:RouterHint}', 'OpenI2Pd TUI shortcut' ],
    [ $installer, 'Filename: "{app}\i2pd-tui.exe"', 'Filename: "{app}\i2pd.exe"',
        'OpenI2Pd TUI shortcut' ],
    [ $installer, 'Comment: "{cm:ConsoleHint}"',
        'Comment: "{cm:ConsoleHint}"; Parameters: "--service"',
        'OpenI2Pd TUI shortcut arguments' ],
    [ $installer, 'Name: "{group}\OpenI2Pd Mail"',
        ';Name: "{group}\OpenI2Pd Mail"', 'OpenI2Pd Mail shortcut' ],
    [ $installer, 'Comment: "{cm:MailHint}"', 'Comment: "Open the mail client"',
        'OpenI2Pd Mail shortcut' ],
    [ $installer, 'Comment: "{cm:IrcHint}"', 'Comment: "{cm:MailHint}"',
        'OpenI2Pd IRC shortcut' ],
    [ $installer, 'Comment: "{cm:MailHint}"; Flags: createonlyiffileexists',
        'Comment: "{cm:MailHint}"', 'OpenI2Pd Mail shortcut flags' ],
    [ $installer, '[Icons]' . "\n",
        '[Icons]' . "\n"
          . 'Name: "{group}\OpenI2Pd Extra"; Filename: "{app}\i2pd.exe"; Comment: "{cm:RouterHint}"'
          . "\n",
        'unexpected Windows shortcut OpenI2Pd Extra' ],
    [ $installer, 'IconFilename: {#I2Pd_TuiIcon}', 'IconFilename: {#I2Pd_MailIcon}',
        'OpenI2Pd TUI shortcut icon' ],
    [ $installer, 'IconFilename: {#I2Pd_MailIcon}', 'IconFilename: "{app}\i2pd.exe"',
        'OpenI2Pd Mail shortcut icon' ],
    [ $installer, 'IconFilename: {#I2Pd_IrcIcon}', 'IconFilename: {#I2Pd_TuiIcon}',
        'OpenI2Pd IRC shortcut icon' ],
    [ $installer, '#define I2Pd_TuiIcon "{app}\i2pd.exe"',
        '#define I2Pd_TuiIcon "{app}\other.exe"', 'installer TUI icon fallback' ],
    [ $installer, '#define I2Pd_MailIcon "{app}\i2pd.exe"',
        '#define I2Pd_MailIcon "{app}\i2pd-tui.exe"', 'installer Mail icon fallback' ],
    [ $installer, '#define I2Pd_IrcIcon "{app}\i2pd.exe"',
        '#define I2Pd_IrcIcon "{app}\other.exe"', 'installer IRC icon fallback' ],
    [ $installer, '#ifdef I2Pd_HasMailIcon', '#ifdef I2Pd_HasMailIconDisabled',
        'installer Mail icon source' ],
    [ $installer,
        'Source: ..\Win32\openi2pd-irc.ico; DestDir: {app}; DestName: openi2pd-irc.ico; Flags: ignoreversion',
        'Source: ..\Win32\openi2pd-extra.ico; DestDir: {app}; DestName: openi2pd-extra.ico; Flags: ignoreversion',
        'unexpected Win32 icon reference openi2pd-extra.ico' ],
    [ 'Win32/Resource.rc', 'openi2pd.ico', 'other.ico', 'Windows application icon' ],
    [ 'Win32/Resource.rc2', '"ProductName", "OpenI2Pd"', '"ProductName", "i2pd"',
        'Windows product name' ],
    [ 'Win32/Resource.rc2', 'VALUE "CompanyName", "OpenI2Pd"',
        'VALUE "CompanyName", "i2pd"', 'Windows company name' ],
    [ 'Win32/Resource.rc2', 'VALUE "FileDescription", "OpenI2Pd I2P router"',
        'VALUE "FileDescription", "openi2pd I2P router"',
        'Windows file description' ],
    [ 'Win32/ResourceTui.rc2', 'VALUE "ProductName", "OpenI2Pd"',
        'VALUE "ProductName", "i2pd"', 'Win32/ResourceTui.rc2 product name' ],
    [ 'Win32/ResourceTui.rc2', 'VALUE "CompanyName", "OpenI2Pd"',
        'VALUE "CompanyName", "i2pd"', 'Win32/ResourceTui.rc2 company name' ],
    [ 'Win32/ResourceTui.rc2',
        'VALUE "FileDescription", "OpenI2Pd terminal user interface"',
        'VALUE "FileDescription", "openi2pd terminal user interface"',
        'Win32/ResourceTui.rc2 file description' ],
    [ 'Win32/ResourceTui.rc2', 'MAINICON ICON "openi2pd-tui.ico"',
        'MAINICON ICON "openi2pd-other.ico"', 'Win32/ResourceTui.rc2 icon fallback' ],
    [ 'Win32/ResourceMail.rc2', 'MAINICON ICON "openi2pd.ico"',
        'MAINICON ICON "other.ico"', 'Win32/ResourceMail.rc2 icon fallback' ],
    [ 'Win32/ResourceMail.rc2', 'VALUE "OriginalFilename", "i2pd-mail.exe"',
        'VALUE "OriginalFilename", "i2pd-other.exe"',
        'Win32/ResourceMail.rc2 original filename' ],
    [ 'Win32/ResourceIrc.rc2', 'defined(I2PD_APP_ICON_IRC)',
        'defined(I2PD_APP_ICON_OTHER)', 'Win32/ResourceIrc.rc2 icon fallback' ],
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

{
    my $missing_rel = 'Win32/ResourceMail.rc2';
    my $path = File::Spec->catfile( $tmp, split m{/}x, $missing_rel );
    unlink $path or croak "unlink $path: $!";
    ( $status, $output ) = capture_validator( '--launchers-only', $tmp );
    is( $status, 1 << 8, 'reject missing Windows resource script' );
    like( $output, qr/launcher:\s+cannot\ read\ \Q$missing_rel\E/x,
        'identify missing Windows resource script' );
    write_fixture( $missing_rel, $source{$missing_rel} );
}

# Build a complete isolated copy so full-validator regressions can mutate
# canonical assets, tokens and the MkDocs mirror without touching the tree.
for my $rel (
    qw(
    assets/branding docs/assets/branding docs/design contrib/artwork docs/img
    docs/branding docs/stylesheets
    android/app/src/main/res/values
    android/app/src/main/res/values-night
    android/app/src/main/res/drawable
    android/app/src/main/res/mipmap-anydpi
    android/app/src/main/res/mipmap-anydpi-v33 Win32
    )
  )
{
    copy_tree($rel);
}
for my $rel (
    qw(
    contrib/openi2pd.desktop build/win_installer.iss
    tui/Theme.h libi2pd_client/HTTPProxy.cpp
    )
  )
{
    my $path = File::Spec->catfile( $root, split m{/}x, $rel );
    open my $fh, '<:raw', $path or croak "open $rel: $!";
    local $/ = undef;
    my $text = <$fh>;
    close $fh or croak "close $rel: $!";
    write_full( $rel, $text );
}

( $status, $output ) = capture_validator($tmp);
is( $status, 0, 'full validator accepts isolated fixture tree' );
like( $output, qr/branding\ validation\ passed/x,
    'isolated fixture reports success' );

sub full_failure {
    my ( $rel, $old, $new, $diagnostic, $pattern ) = @_;
    my $original = read_full($rel);
    my $changed  = $original;
    croak "stale full fixture: $old" unless $changed =~ s/\Q$old\E/$new/x;
    write_full( $rel, $changed );
    ( $status, $output ) = capture_validator($tmp);
    is( $status, 1 << 8, "reject $diagnostic" );
    like( $output, $pattern, "identify $diagnostic" );
    write_full( $rel, $original );
    return;
}

my $symbol = 'assets/branding/symbol.svg';
full_failure( $symbol, '</svg>', '<script>1</script></svg>',
    'SVG script', qr/symbol\.svg\ contains\ forbidden\ <script>/x );
full_failure( $symbol, '</svg>', '<text>1</text></svg>',
    'SVG text', qr/symbol\.svg\ contains\ forbidden\ <text>/x );
full_failure( $symbol, '</svg>', '<image href="x.png"/></svg>',
    'SVG image', qr/symbol\.svg\ contains\ forbidden\ <image>/x );
full_failure( $symbol, '</svg>', '<foreignObject/></svg>',
    'SVG foreignObject', qr/symbol\.svg\ contains\ forbidden\ <foreignObject>/x );
full_failure( $symbol, '</svg>',
    '<use href="https://example.invalid/x"/></svg>',
    'SVG external href', qr/symbol\.svg\ contains\ forbidden\ non-fragment\ href/x );
full_failure( $symbol, '</svg>',
    '<rect fill="url(http://example.invalid/g)"/></svg>',
    'SVG external url', qr/symbol\.svg\ contains\ forbidden\ non-fragment\ url/x );
full_failure( $symbol, '</svg>',
    '<style>path{fill:#162737}</style></svg>',
    'SVG style block', qr/symbol\.svg\ contains\ forbidden\ <style>/x );
full_failure( $symbol, '</svg>',
    '<a href="#x"><path d="M0 0"/></a></svg>',
    'SVG active element', qr/forbidden\ active/x );
full_failure( $symbol, '</svg>',
    '<rect fill="#16273700"/></svg>',
    'SVG non-opaque alpha', qr/symbol\.svg\ has\ non-opaque\ SVG\ fill\ alpha/x );
full_failure( $symbol, '</svg>',
    '<image href="data:image/png;base64,AA"/></svg>',
    'SVG data URI', qr/symbol\.svg\ contains\ forbidden\ data\ URI/x );
full_failure( $symbol, 'fill="#00B2B4"', 'fill="#123456"',
    'SVG non-palette fill',
    qr/symbol\.svg\ contains\ non-canonical\ SVG\ fill\ \#123456/x );
full_failure( 'assets/branding/icons/scalable/router.svg',
    'stroke="#162737"', 'stroke="#123456"',
    'SVG non-palette stroke',
    qr/router\.svg\ contains\ non-canonical\ SVG\ stroke\ \#123456/x );
full_failure( 'assets/branding/logo-vertical.svg', '</svg>',
    '<!-- drift --></svg>', 'logo-vertical alias',
    qr/logo-vertical\.svg\ must\ alias\ assets\/branding\/logo\.svg/x );
full_failure( 'assets/branding/colors/palette.json',
    '"accent": "#007C7A"', '"accent-removed": "#007C7A"',
    'missing light semantic role',
    qr/palette\.json\ missing\ light\ semantic\ role\ accent/x );
full_failure( 'assets/branding/design-tokens.json',
    '"iconography": {', '"iconography-removed": {',
    'missing design token group',
    qr/design-tokens\.json\ missing\ iconography\ tokens/x );
full_failure( 'docs/stylesheets/brand.css',
    '#007C7A', '#123456', 'non-canonical CSS literal',
    qr/brand\.css\ contains\ non-canonical\ CSS\ colour\ \#123456/x );
full_failure( 'assets/branding/colors/palette.css',
    '#007C7A', '#07C', 'non-six-digit CSS literal',
    qr/palette\.css\ contains\ non-six-digit\ CSS\ colour\ \#07C/x );

my $mirror_logo = read_full('docs/assets/branding/logo.svg');
{
    my $path = File::Spec->catfile( $tmp, qw(docs assets branding logo.svg) );
    unlink $path or croak "unlink $path: $!";
    ( $status, $output ) = capture_validator($tmp);
    is( $status, 1 << 8, 'reject missing mirror file' );
    like( $output, qr{docs/assets/branding/logo\.svg\ is\ missing}x,
        'identify missing mirror file' );
    write_full( 'docs/assets/branding/logo.svg', $mirror_logo );
}

{
    my $extra = 'docs/assets/branding/extra.svg';
    write_full( $extra,
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1 1">'
          . '<path fill="#162737" d="M0 0"/></svg>' );
    ( $status, $output ) = capture_validator($tmp);
    is( $status, 1 << 8, 'reject extra mirror file' );
    like( $output,
        qr{is\ not\ present\ in\ assets/branding}x,
        'identify extra mirror file' );
    my $path = File::Spec->catfile( $tmp, qw(docs assets branding extra.svg) );
    unlink $path or croak "unlink $path: $!";
}

done_testing();
