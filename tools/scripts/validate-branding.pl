#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: validate branding.
#
# Validates the branding asset inventory, SVG vector constraints, PNG
# dimensions, palette definitions, documentation mirror hashes and
# localized desktop launchers. It reads files without rendering assets
# or running the installer.
#

use strict;
use warnings;
use 5.016;
use File::Spec;
use Cwd         qw(abs_path);
use Carp        qw(croak);
use Digest::SHA ();
use Encode      qw(decode FB_CROAK);
use FindBin     qw($Bin);

my $default_root =
  File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir );
my $launchers_only = @ARGV && $ARGV[0] eq '--launchers-only';
shift @ARGV if $launchers_only;
my $root = abs_path( defined $ARGV[0] ? $ARGV[0] : $default_root );
die "branding validation: cannot resolve repository root\n"
  unless defined $root;
die "branding validation: $root is not the repository root\n"
  unless $launchers_only || -d File::Spec->catdir( $root, 'assets', 'branding' );
my @required = qw(
  assets/branding/logo.svg
  assets/branding/logo.png
  assets/branding/symbol.svg
  assets/branding/symbol.png
  assets/branding/logo-horizontal.svg
  assets/branding/logo-monochrome.svg
  assets/branding/logo-light.svg
  assets/branding/logo-dark.svg
  assets/branding/logo-original.png
  assets/branding/colors.md
  contrib/artwork/open-i2pd-icon.svg
  contrib/artwork/openi2pd-256.png
  docs/img/logo.png
  docs/img/favicon.ico
  Win32/openi2pd.ico
  android/app/src/main/res/mipmap-anydpi/ic_launcher.xml
  android/app/src/main/res/mipmap-anydpi-v33/ic_launcher.xml
  docs/branding/README.md
  docs/branding/colors.md
  docs/branding/logo-usage.md
  docs/branding/assets.md
  docs/assets/branding/colors.md
  docs/assets/branding/logo.svg
  docs/assets/branding/symbol.svg
  docs/assets/branding/logo-horizontal.svg
  docs/assets/branding/logo-monochrome.svg
  docs/assets/branding/logo-light.svg
  docs/assets/branding/logo-dark.svg
  docs/assets/branding/logo.png
  docs/assets/branding/symbol.png
  docs/assets/branding/logo-original.png
);

my $failed = 0;

sub launcher_error {
    my ($detail) = @_;
    print STDERR "launcher: $detail\n";
    $failed++;
    return;
}

sub launcher_source {
    my ($rel) = @_;
    my $path = File::Spec->catfile( $root, split m{/}x, $rel );
    open my $fh, '<:raw', $path or do {
        launcher_error("cannot read $rel");
        return '';
    };
    local $/ = undef;
    my $bytes = <$fh> // '';
    close $fh or croak "close $rel: $!";
    my $text = eval { decode( 'UTF-8', $bytes, FB_CROAK ) };
    if ($@) {
        launcher_error("invalid UTF-8 text in $rel");
        return '';
    }
    $text =~ s/\r\n/\n/gx;
    my $control = qr/[\x00-\x08\x0B-\x1F\x7F-\x9F]/x;
    my $bidi    = qr/[\x{061C}\x{200E}\x{200F}]/x;
    my $separators = qr/[\x{2028}-\x{202E}\x{2066}-\x{2069}\x{FEFF}]/x;
    if ( $text =~ $control || $text =~ $bidi || $text =~ $separators ) {
        launcher_error("control character in $rel");
        return '';
    }
    return $text;
}

sub check_desktop_entry {
    my $text = launcher_source('contrib/openi2pd.desktop');
    my %entry;
    my $in_entry = 0;
    for my $line ( split /\n/x, $text ) {
        if ( $line =~ /^\[/x ) {
            $in_entry = $line eq '[Desktop Entry]';
            next;
        }
        next unless $in_entry && $line =~ /^([A-Za-z0-9_\[\]]+)=(.*)$/x;
        my ( $key, $value ) = ( $1, $2 );
        launcher_error("duplicate $key") if exists $entry{$key};
        $entry{$key} = $value;
    }
    my %fixed = (
        Type => 'Application', Exec => 'i2pd-tui',
        Icon => 'openi2pd',    Terminal => 'true'
    );
    for my $key ( sort keys %fixed ) {
        launcher_error("desktop $key")
          unless ( $entry{$key} // '' ) eq $fixed{$key};
    }
    # A bare zh entry would select Simplified Chinese in other regions.
    for my $field (qw(Name GenericName Comment Keywords)) {
        launcher_error("unscoped Chinese $field")
          if exists $entry{ $field . '[zh]' };
        for my $suffix ( '', '[es]', '[ru]', '[zh_CN]', '[zh_SG]' ) {
            my $key = $field . $suffix;
            my $value = $entry{$key} // '';
            if ( $field eq 'Keywords' ) {
                launcher_error("desktop $key")
                  unless $value =~ /(?:^|;)I2P;/x
                  && $value =~ /(?:^|;)i2pd-tui;/x && $value =~ /;$/x;
                next;
            }
            my $token = $field eq 'GenericName' ? 'I2P' : 'openi2pd';
            launcher_error("desktop $key") unless $value =~ /\b$token\b/x;
        }
    }
    return;
}

sub parse_windows_installer {
    my ($setup) = @_;
    my ( %settings, %messages, %icons, @languages );
    my $section = '';
    for my $line ( split /\n/x, $setup ) {
        if ( $line =~ /^\[(\w+)\]$/x ) {
            $section = $1;
            next;
        }
        if ( $section eq 'Setup' && $line =~ /^(\w+)=(.*)$/x ) {
            my ( $key, $value ) = ( $1, $2 );
            launcher_error("duplicate installer $key") if exists $settings{$key};
            $settings{$key} = $value;
        }
        if ( $section eq 'Languages' && $line =~ /^Name:/x ) {
            push @languages, $line;
        }
        if ( $section eq 'CustomMessages' && $line =~ /^(\w+\.\w+)=(.*)$/x ) {
            my ( $key, $value ) = ( $1, $2 );
            launcher_error("duplicate $key") if exists $messages{$key};
            $messages{$key} = $value;
        }
        if ( $section eq 'Icons' && $line =~ /^Name:\h*"\{group\}\\([^"]+)";/x ) {
            my $name = $1;
            launcher_error("duplicate $name shortcut") if exists $icons{$name};
            $icons{$name} = $line;
        }
        elsif ( $section eq 'Icons' && $line =~ /^\h*Name:/ix ) {
            launcher_error('unknown Windows shortcut syntax');
        }
    }
    return ( \%settings, \%messages, \%icons, \@languages );
}

sub check_windows_shortcuts {
    my ( $icons, $messages ) = @_;
    my %targets = (
        Router  => [ 'openi2pd',        '{app}\i2pd.exe' ],
        Console => [ 'openi2pd TUI',    '{app}\i2pd-tui.exe' ],
        Manual  => [ 'openi2pd Manual', '{win}\hh.exe' ],
        Readme  => [ 'Readme',          '{app}\Readme.txt' ],
    );
    for my $kind ( sort keys %targets ) {
        my ( $name, $path ) = @{ $targets{$kind} };
        my $line = $icons->{$name} // '';
        my $hint = $kind . 'Hint';
        launcher_error("$name shortcut")
          unless $line =~ /;\h*Filename:\h*"\Q$path\E"(?:;|$)/x
          && $line =~ /;\h*Comment:\h*"\{cm:$hint\}"(?:;|$)/x;
        launcher_error("$name shortcut arguments")
          if $kind ne 'Manual' && $line =~ /;\h*Parameters\h*:/ix;
        for my $lang (qw(en es ru zhHans)) {
            my $key = "$lang.$hint";
            launcher_error("installer $key")
              unless ( $messages->{$key} // '' ) =~ /\bopeni2pd\b/x;
        }
    }
    return;
}

sub check_windows_languages {
    my ( $setup, $languages ) = @_;
    my %files = ( es => 'Spanish', ru => 'Russian', zhHans => 'ChineseSimplified' );
    for my $lang ( sort keys %files ) {
        my $expected = qq{Name: "$lang"; MessagesFile: "compiler:Languages\\$files{$lang}.isl"};
        launcher_error("installer language $lang")
          unless grep { $_ eq $expected } @{$languages};
        my $file = $files{$lang};
        my $probe = qq{#ifexist AddBackslash(CompilerPath) + "Languages\\$file.isl"};
        my $language_define = qr/^\h*\Q$probe\E\s+\#define\h+I2Pd_$file\s+/mx;
        my $language_end = qr/\Q$expected\E\s+\#endif$/mx;
        my $language_guard = qr/$language_define$language_end/mx;
        launcher_error("installer language guard $lang")
          unless $setup =~ $language_guard
          && $setup =~ /^\#ifdef\h+I2Pd_$file\n(?:$lang\.\w+=[^\n]*\n){4}\#endif$/mx;
    }
    return;
}

sub check_windows_launchers {
    my $rc = launcher_source('Win32/Resource.rc');
    my $version = launcher_source('Win32/Resource.rc2');
    launcher_error('Windows application icon')
      unless $rc =~ /^MAINICON\h+ICON\h+"openi2pd\.ico"$/mx;
    launcher_error('Windows product name')
      unless $version =~ /^\h*VALUE\h+"ProductName",\h*"openi2pd"$/mx;

    # Inspect literal source entries. Only ISCC can confirm which
    # language files exist and which preprocessor branches apply.
    my $setup = launcher_source('build/win_installer.iss');
    my ( $settings, $messages, $icons, $languages ) =
      parse_windows_installer($setup);
    # These are upgrade identities. The directory and artifact retain
    # their historical spelling even when visible labels change.
    my %identity = (
        AppID                => '{{09F80FCB-ED87-4A5E-8539-16C38DFEC7F8}',
        AppName              => '{#I2Pd_AppName}',
        DefaultDirName       => '{pf}\Open I2Pd',
        DefaultGroupName     => 'openi2pd',
        OutputBaseFilename   => 'setup_open-i2pd_v{#I2Pd_TextVer}',
        UninstallDisplayIcon => '{app}\i2pd.exe',
    );
    launcher_error('installer product name')
      unless $setup =~ /^\#define\h+I2Pd_AppName\h+"openi2pd"$/mx;
    for my $key ( sort keys %identity ) {
        launcher_error("installer $key")
          unless ( $settings->{$key} // '' ) eq $identity{$key};
    }
    check_windows_shortcuts( $icons, $messages );
    launcher_error('installer icon')
      unless ( $settings->{SetupIconFile} // '' ) eq '..\Win32\openi2pd.ico';
    if ( index( $icons->{'openi2pd Manual'} // '',
            'Parameters: """{app}\openi2pd.chm"""' ) < 0 )
    {
        launcher_error('manual shortcut target');
    }
    launcher_error('TUI shortcut icon')
      unless ( $icons->{'openi2pd TUI'} // '' ) =~
      /;\h*IconFilename:\h*"\{app\}\\i2pd\.exe"(?:;|$)/x;
    my $english = 'Name: "en"; MessagesFile: "compiler:Default.isl"';
    launcher_error('installer English fallback')
      unless ( $languages->[0] // '' ) eq $english;
    launcher_error('installer UTF-8 guard')
      unless $setup =~ /^\Q$english\E\s+\#if\h+PREPROCVER\h+>=\h+0x06030000$/mx
      && $setup =~ /^\#endif\s+\[CustomMessages\]$/mx;
    check_windows_languages( $setup, $languages );
    return;
}

check_desktop_entry();
check_windows_launchers();
if ($launchers_only) {
    exit 1 if $failed;
    print "launcher validation passed\n";
    exit 0;
}

sub check_inventory {
    for my $rel (@required) {
        my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
        if ( !-f $path ) {
            print STDERR "missing: $rel\n";
            $failed++;
        }
    }
    return;
}
check_inventory();

sub check_svg_shapes {
    my %svg = map { $_ => 1 } qw(
      logo.svg symbol.svg logo-horizontal.svg logo-monochrome.svg
      logo-light.svg logo-dark.svg
    );
    my @svgs = (
        ( map { "assets/branding/$_" } sort keys %svg ),
        'contrib/artwork/open-i2pd-icon.svg'
    );
    for my $rel (@svgs) {
        my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
        next unless -f $path;
        my $name = $rel;
        open my $fh, '<', $path
          or do { print STDERR "open $name: $!\n"; $failed++; next };
        local $/ = undef;
        my $text = <$fh>;
        close $fh;
        for my $bad (
            '<image',      'data:image',
            '@font-face',  '<text',
            'font-family', '<script',
            'xlink:href="http'
          )
        {
            if ( index( $text, $bad ) >= 0 ) {
                print STDERR "$name contains forbidden $bad\n";
                $failed++;
            }
        }
        if (   $text !~ / <svg\b /x
            || $text !~ / <path\b /x
            || $text !~ / viewBox= /x )
        {
            print STDERR "$name is not an SVG path document with a viewBox\n";
            $failed++;
        }
    }
    return;
}
check_svg_shapes();

sub png_size {
    my ($path) = @_;

    # Read only the signature and the first chunk header: IHDR must be
    # the first chunk, and its payload starts with two big-endian 32-bit
    # sizes. Parsing the header instead of trusting a tool keeps the
    # check offline.
    open my $fh, '<:raw', $path or return;
    my $count = read( $fh, my $header, 24 );
    close $fh;
    return
         unless defined $count
      && $count == 24
      && substr( $header, 0,  8 ) eq "\x89PNG\r\n\x1a\n"
      && substr( $header, 12, 4 ) eq 'IHDR';
    my ( $w, $h ) = unpack( 'NN', substr( $header, 16, 8 ) );
    return ( $w, $h );
}

sub check_png_dimensions {
    for my $pair (
        [ 'assets/branding/logo.png',          1254, 1254 ],
        [ 'assets/branding/symbol.png',        1024, 1024 ],
        [ 'assets/branding/logo-original.png', 1254, 1254 ],
        [ 'contrib/artwork/openi2pd-256.png',  256,  256 ],
        [ 'docs/img/logo.png',                 512,  512 ],
      )
    {
        my ( $rel, $w, $h ) = @$pair;
        my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
        next unless -f $path;
        my ( $pw, $ph ) = png_size($path);
        if ( !defined $pw || $pw != $w || $ph != $h ) {
            print STDERR "$rel has unexpected dimensions\n";
            $failed++;
        }
    }
    return;
}
check_png_dimensions();

sub ico_sizes {
    my ($path) = @_;
    open my $fh, '<:raw', $path or return;
    my @sizes = read_ico_sizes($fh);
    close $fh;
    return @sizes;
}

sub read_ico_sizes {
    my ($fh) = @_;

    # ICONDIR: reserved(0), type(1 = icon), image count. Each 16-byte
    # ICONDIRENTRY starts with width and height as single bytes, where 0
    # encodes 256. Only square entries are recorded; the expected lists
    # below compare the complete sorted set, so an added or dropped size
    # fails.
    read( $fh, my $header, 6 );
    return unless defined $header && length($header) == 6;
    my ( $reserved, $type, $count ) = unpack( 'vvv', $header );
    return unless $reserved == 0 && $type == 1;
    my @sizes;
    for ( 1 .. $count ) {
        read( $fh, my $entry, 16 );
        return unless defined $entry && length($entry) == 16;
        my ( $width, $height ) = unpack( 'CC', $entry );
        $width  = 256 if $width == 0;
        $height = 256 if $height == 0;
        push @sizes, $width if $width == $height;
    }
    return @sizes;
}

sub check_ico_dimensions {
    for my $pair (
        [ 'docs/img/favicon.ico', [ 16, 32, 48, 64 ] ],
        [ 'Win32/openi2pd.ico',   [ 16, 24, 32, 48, 64, 128, 256 ] ],
      )
    {
        my ( $rel, $expected ) = @$pair;
        my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
        next unless -f $path;
        my @actual = sort { $a <=> $b } ico_sizes($path);
        my @wanted = sort { $a <=> $b } @$expected;
        if ( join( ',', @actual ) ne join( ',', @wanted ) ) {
            print STDERR "$rel has unexpected ICO sizes ("
              . join( ',', @actual ) . ")\n";
            $failed++;
        }
    }
    return;
}
check_ico_dimensions();

sub file_hash {
    my ($path) = @_;
    open my $fh, '<:raw', $path or croak "open $path: $!";
    my $digest = Digest::SHA->new(256)->addfile($fh)->hexdigest;
    close $fh or croak "close $path: $!";
    return $digest;
}

sub check_originals {
    my $symbol_path =
      File::Spec->catfile( $root, 'assets', 'branding', 'symbol.svg' );
    my $artwork_path =
      File::Spec->catfile( $root, 'contrib', 'artwork', 'open-i2pd-icon.svg' );
    if ( -f $symbol_path && -f $artwork_path ) {
        my $symbol_hash  = file_hash($symbol_path);
        my $artwork_hash = file_hash($artwork_path);
        if ( $symbol_hash ne $artwork_hash ) {
            print STDERR
"contrib/artwork/open-i2pd-icon.svg differs from assets/branding/symbol.svg\n";
            $failed++;
        }
    }

    my $original =
      File::Spec->catfile( $root, 'assets', 'branding', 'logo-original.png' );
    if ( -f $original ) {
        my $expected =
          '9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f';
        my $actual = file_hash($original);
        if ( $actual ne $expected ) {
            print STDERR "logo-original.png SHA-256 changed\n";
            $failed++;
        }
    }
    return;
}
check_originals();

# Palette centralization: every hex value in a platform file must appear
# in assets/branding/colors.md. This catches an Android/TUI/CSS palette
# drifting away from the canonical source without requiring a build.
my %canonical;
my $colors_rel  = 'assets/branding/colors.md';
my $colors_path = File::Spec->catfile( $root, split m{ / }x, $colors_rel );
if ( open my $colors_fh, '<', $colors_path ) {
    while ( my $line = <$colors_fh> ) {
        if ( $line =~ / ^\|\s*`[^`]+`\s*\|\s*`(\#[0-9A-Fa-f]{6})`\s*\| /x ) {
            $canonical{ uc $1 } = 1;
        }
    }
    close $colors_fh;
}
else {
    print STDERR "cannot read $colors_rel\n";
    $failed++;
}

sub check_palette_file {
    my ( $rel, $pattern ) = @_;
    my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
    if ( !-f $path ) {
        print STDERR "palette file missing: $rel\n";
        $failed++;
        return 0;
    }
    open my $fh, '<', $path
      or do { print STDERR "open $rel: $!\n"; $failed++; return 0 };
    local $/ = undef;
    my $text = <$fh>;
    close $fh;
    my $count = 0;
    while ( $text =~ /$pattern/gx ) {
        my $hex = uc $1;
        $hex = "#$hex" unless $hex =~ / ^\# /x;
        $count++;
        if ( !$canonical{$hex} ) {
            print STDERR "$rel contains non-canonical colour $hex\n";
            $failed++;
        }
    }
    if ( $count == 0 ) {
        print STDERR "$rel contains no palette values\n";
        $failed++;
    }
    return $count;
}

for my $core ( '#00B2B4', '#078DE4', '#162737' ) {
    if ( !$canonical{$core} ) {
        print STDERR "canonical palette is missing $core\n";
        $failed++;
    }
}

check_palette_file(
    'android/app/src/main/res/values/colors.xml',
    qr/ \bcolor\b[^>]*>\s*(\#[0-9A-Fa-f]{6})\s*< /x
);
check_palette_file(
    'android/app/src/main/res/values-night/colors.xml',
    qr/ \bcolor\b[^>]*>\s*(\#[0-9A-Fa-f]{6})\s*< /x
);
check_palette_file( 'docs/stylesheets/brand.css',
    qr/ --oi-[a-z-]+\s*:\s*(\#[0-9A-Fa-f]{6}) /x );
check_palette_file( 'tui/Theme.h',
    qr/ FromHex\s*\(\s*0x([0-9A-Fa-f]{6})\s*\) /x );
check_palette_file( 'libi2pd_client/HTTPProxy.cpp',
    qr/ (?:color|background)\s*:\s*(\#[0-9A-Fa-f]{6}) /x );

sub normalize_hex {
    my ($hex) = @_;

    # Android vectors and SVG fills may spell the same opaque colour as
    # #AARRGGBB. Collapse an opaque FF alpha prefix onto the 6-digit
    # token that colors.md declares; a non-opaque value stays distinct
    # and fails.
    $hex = uc $hex;
    $hex =~ s/ ^\# //x;
    if ( length($hex) == 8 && substr( $hex, 0, 2 ) eq 'FF' ) {
        $hex = substr( $hex, 2 );
    }
    return "#$hex";
}

# Brand SVG and Android vector fills must also use the canonical
# palette. Do not apply this to generic UI action icons: they use
# #FF000000 plus a theme tint, not a brand colour.
sub check_svg_palette {
    my ($rel) = @_;
    my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
    return unless -f $path;
    open my $fh, '<', $path
      or do { print STDERR "open $rel: $!\n"; $failed++; return };
    local $/ = undef;
    my $text = <$fh>;
    close $fh;
    while ( $text =~ / fill="(\#[0-9A-Fa-f]{6})" /gx ) {
        my $hex = normalize_hex($1);
        if ( !$canonical{$hex} ) {
            print STDERR "$rel contains non-canonical SVG fill $hex\n";
            $failed++;
        }
    }
    return;
}

for my $rel (
    qw(
    assets/branding/logo.svg
    assets/branding/symbol.svg
    assets/branding/logo-horizontal.svg
    assets/branding/logo-monochrome.svg
    assets/branding/logo-light.svg
    assets/branding/logo-dark.svg
    contrib/artwork/open-i2pd-icon.svg
    )
  )
{
    check_svg_palette($rel);
}

sub check_android_vector_palette {
    my ($rel) = @_;
    my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
    return unless -f $path;
    open my $fh, '<', $path
      or do { print STDERR "open $rel: $!\n"; $failed++; return };
    local $/ = undef;
    my $text = <$fh>;
    close $fh;
    while ( $text =~ / android:fillColor="(\#[0-9A-Fa-f]{6,8})" /gx ) {
        my $hex = normalize_hex($1);
        if ( !$canonical{$hex} ) {
            print STDERR "$rel contains non-canonical vector fill $hex\n";
            $failed++;
        }
    }
    return;
}

for my $rel (
    qw(
    android/app/src/main/res/drawable/ic_logo.xml
    android/app/src/main/res/drawable/ic_launcher_foreground.xml
    android/app/src/main/res/drawable/ic_launcher_monochrome.xml
    android/app/src/main/res/drawable/ic_logo_monochrome.xml
    )
  )
{
    check_android_vector_palette($rel);
}

sub check_mirrors {

    # The MkDocs mirror must not silently drift from the canonical SVG
    # masters.
    for my $name (
        qw(logo.svg symbol.svg logo-horizontal.svg logo-monochrome.svg logo-light.svg logo-dark.svg
        logo.png symbol.png logo-original.png)
      )
    {
        my $canonical =
          File::Spec->catfile( $root, 'assets', 'branding', $name );
        my $mirror =
          File::Spec->catfile( $root, 'docs', 'assets', 'branding', $name );
        if ( !-f $canonical || !-f $mirror ) {
            print STDERR "docs/assets/branding/$name is missing\n";
            $failed++;
            next;
        }
        my $canonical_hash = file_hash($canonical);
        my $mirror_hash    = file_hash($mirror);
        if ( $canonical_hash ne $mirror_hash ) {
            print STDERR
              "docs/assets/branding/$name differs from assets/branding/$name\n";
            $failed++;
        }
    }

    my $docs_colors =
      File::Spec->catfile( $root, 'docs', 'assets', 'branding', 'colors.md' );
    if ( -f $docs_colors ) {
        my $canonical_hash = file_hash($colors_path);
        my $docs_hash      = file_hash($docs_colors);
        if ( $canonical_hash ne $docs_hash ) {
            print STDERR
              "docs/assets/branding/colors.md differs from $colors_rel\n";
            $failed++;
        }
    }
    return;
}
check_mirrors();

if ($failed) {
    print STDERR "branding validation failed ($failed issue(s))\n";
    exit 1;
}
print
"branding validation passed (palette matches $colors_rel; docs copy is identical)\n";
exit 0;

=head1 NAME

validate-branding.pl - verify the branding inventory, palette and launchers

=head1 SYNOPSIS

    perl tools/scripts/validate-branding.pl [ROOT]
    perl tools/scripts/validate-branding.pl --launchers-only [ROOT]

ROOT defaults to the repository containing the script. The full check
requires F<assets/branding/>. All input paths are relative to ROOT.

C<--launchers-only> reads the desktop entry, installer script and
Windows resource scripts. It accepts a fixture directory without
F<assets/branding/>. It does not check artwork or preprocess the installer.

=head1 DESCRIPTION

Read-only validator for the visual identity. It fails when:

=over 4

=item *

the desktop entry or Windows shortcuts lose their localized labels,
target the wrong executable or drop the application icon or product name;

=item *

a required asset is missing (canonical SVGs and PNGs, the MkDocs mirror under
F<docs/assets/branding/>, the Windows ICO, the Android adaptive-icon
descriptors, or the branding pages);

=item *

an SVG embeds a raster image, a font, script content, a remote reference or
plain text instead of real C<< <path> >> geometry with a C<viewBox>;

=item *

a PNG's IHDR size or an ICO's size set differs from the pinned layout;

=item *

F<contrib/artwork/open-i2pd-icon.svg> or the supplied
F<assets/branding/logo-original.png> no longer matches its pinned digest (the
original is the reference artwork and must not be edited);

=item *

a platform colour literal is absent from F<assets/branding/colors.md>, or one
of the three core tokens is missing from that table; or

=item *

a canonical SVG or the MkDocs mirror drifted (byte-identical copies expected).

=back

All problems are collected before the exit status is decided, so one run
reports the complete set instead of stopping at the first defect.

=head1 FILE FORMATS

The canonical palette is read from the Markdown table in
F<assets/branding/colors.md>: a row whose second column is a six-digit hex
value declares a token. Brand SVG C<fill> values and Android
C<android:fillColor> values must resolve to one of those tokens; an opaque
C<#AARRGGBB> spelling is normalised to the same token. Generic UI action icons
are deliberately not checked because they use a theme tint, not a brand
colour.

=head1 OUTPUT AND EXIT STATUS

Each defect is printed on STDERR. The full check also prints the
failure count. Exit 0 with a one-line summary on STDOUT when clean,
1 when any defect was found. An unresolved ROOT or a missing branding
directory in a full check aborts through C<die> (typically status 255).

=head1 DEPENDENCIES

Core Perl only (strict, warnings, File::Spec, Cwd, Carp, Digest::SHA,
Encode, FindBin, 5.016). No SVG renderer, image library or MkDocs run
is involved.

=head1 SECURITY AND PORTABILITY

Read-only and offline: nothing is written or fetched, SVG content is never
rendered or executed, and every digest is computed locally. The OpenBSD base
interpreter provides all dependencies.
