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
use File::Find  ();
use FindBin     qw($Bin);
use JSON::PP    ();

my $default_root =
  File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir );
my $launchers_only = @ARGV && $ARGV[0] eq '--launchers-only';
shift @ARGV if $launchers_only;
my $root = abs_path( defined $ARGV[0] ? $ARGV[0] : $default_root );
die "branding validation: cannot resolve repository root\n"
  unless defined $root;
die "branding validation: $root is not the repository root\n"
  unless $launchers_only || -d File::Spec->catdir( $root, 'assets', 'branding' );
sub mirror_branding_paths {
    my ($sources) = @_;
    my @mirrors;
    for my $rel (@$sources) {
        ( my $mirror = $rel ) =~
          s{^assets/branding/}{docs/assets/branding/}x;
        push @mirrors, $mirror;
    }
    return @mirrors;
}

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
  Win32/Resource.rc
  Win32/Resource.rc2
  Win32/ResourceTui.rc2
  Win32/ResourceMail.rc2
  Win32/ResourceIrc.rc2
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

my @semantic_icons = qw(
  router network transport peers tunnels destinations services address-book
  statistics diagnostics logs logs-empty dashboard more search reload battery
  check info graceful contacts transfers settings security privacy mail irc
  torrents storage notifications help about start stop connect disconnect sync
  download upload pause resume verify encryption signature verified unverified
  warning error
);

my @new_branding_canonical = qw(
  assets/branding/wordmark.svg
  assets/branding/wordmark-light.svg
  assets/branding/wordmark-monochrome.svg
  assets/branding/logo-vertical.svg
  assets/branding/logo-horizontal-light.svg
  assets/branding/logo-horizontal-dark.svg
  assets/branding/logo-horizontal-monochrome.svg
  assets/branding/logo-horizontal-monochrome-light.svg
  assets/branding/logo-horizontal-high-contrast.svg
  assets/branding/symbol-light.svg
  assets/branding/symbol-dark.svg
  assets/branding/symbol-monochrome.svg
  assets/branding/symbol-monochrome-light.svg
  assets/branding/symbol-high-contrast.svg
  assets/branding/logo-monochrome-light.svg
  assets/branding/logo-high-contrast.svg
  assets/branding/icon-small.svg
  assets/branding/icon-distribution.svg
  assets/branding/colors/palette.json
  assets/branding/colors/palette.css
  assets/branding/design-tokens.json
  assets/branding/github/social-preview.svg
  assets/branding/github/banner.svg
  assets/branding/icons/app/openi2pd-router.svg
  assets/branding/icons/app/openi2pd-tui.svg
  assets/branding/icons/app/openi2pd-cli.svg
  assets/branding/icons/app/openi2pd-torrents.svg
  assets/branding/icons/app/openi2pd-mail.svg
  assets/branding/icons/app/openi2pd-irc.svg
);

my @future_branding_assets = qw(
  assets/branding/terminal/ascii-logo.txt
  assets/branding/terminal/unicode-logo.txt
  assets/branding/terminal/compact-ascii.txt
  assets/branding/terminal/compact-unicode.txt
  assets/branding/guidelines/BRAND-GUIDELINES.md
  assets/branding/guidelines/DESIGN-SYSTEM.md
  assets/branding/guidelines/ICONOGRAPHY.md
);

my @new_icon_assets = (
    ( map { "assets/branding/icons/scalable/$_.svg" } @semantic_icons ),
    ( map { "assets/branding/icons/monochrome/$_.svg" } @semantic_icons ),
);

my @all_new_branding =
  ( @new_branding_canonical, @future_branding_assets, @new_icon_assets );
push @required, @all_new_branding;
push @required, mirror_branding_paths( \@all_new_branding );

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
            my $token = $field eq 'GenericName' ? 'I2P' : 'OpenI2Pd';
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

my @windows_message_names =
  qw(RouterHint ConsoleHint MailHint IrcHint ManualHint ReadmeHint);

sub check_windows_shortcuts {
    my ( $icons, $messages ) = @_;
    my %targets = (
        Router  => [ 'OpenI2Pd',        '{app}\i2pd.exe',     'RouterHint',  undef ],
        Console => [ 'OpenI2Pd TUI',    '{app}\i2pd-tui.exe', 'ConsoleHint', 'Tui' ],
        Mail    => [ 'OpenI2Pd Mail',   '{app}\i2pd-mail.exe', 'MailHint',   'Mail' ],
        Irc     => [ 'OpenI2Pd IRC',    '{app}\i2pd-irc.exe', 'IrcHint',    'Irc' ],
        Manual  => [ 'OpenI2Pd Manual', '{win}\hh.exe',       'ManualHint',  undef ],
        Readme  => [ 'Readme',          '{app}\Readme.txt',   'ReadmeHint',  undef ],
    );
    my %expected_names = map { $targets{$_}[0] => 1 } keys %targets;
    for my $kind ( sort keys %targets ) {
        my ( $name, $path, $hint, $icon_kind ) = @{ $targets{$kind} };
        my $line = $icons->{$name} // '';
        launcher_error("$name shortcut")
          unless $line =~ /;\h*Filename:\h*"\Q$path\E"(?:;|$)/x
          && $line =~ /;\h*Comment:\h*"\{cm:\Q$hint\E\}"(?:;|$)/x;
        launcher_error("$name shortcut arguments")
          if $kind ne 'Manual' && $line =~ /;\h*Parameters\h*:/ix;
        if ( defined $icon_kind ) {
            my $macro = "I2Pd_${icon_kind}Icon";
            launcher_error("$name shortcut icon")
              unless $line =~ /;\h*IconFilename:\h*\{\#\Q$macro\E\}(?:;|$)/x;
            launcher_error("$name shortcut flags")
              unless $line =~ /;\h*Flags:\h*[^;]*\bcreateonlyiffileexists\b/x;
        }
    }
    for my $name ( sort keys %$icons ) {
        next if $expected_names{$name};
        launcher_error("unexpected Windows shortcut $name");
    }
    for my $hint (@windows_message_names) {
        for my $lang (qw(en es ru zhHans)) {
            my $key = "$lang.$hint";
            launcher_error("installer $key")
              unless ( $messages->{$key} // '' ) =~ /\bOpenI2Pd\b/x;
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
          && $setup =~ /^\#ifdef\h+I2Pd_$file\n(?:$lang\.\w+=[^\n]*\n){6}\#endif$/mx;
    }
    return;
}

sub check_windows_core_resources {
    my $rc      = launcher_source('Win32/Resource.rc');
    my $version = launcher_source('Win32/Resource.rc2');
    my $description = 'OpenI2Pd I2P router';
    my $description_pattern =
      qr/^\h*VALUE\h+"FileDescription",\h*"\Q$description\E"$/mx;
    launcher_error('Windows application icon')
      unless $rc =~ /^MAINICON\h+ICON\h+"openi2pd\.ico"$/mx;
    launcher_error('Windows product name')
      unless $version =~ /^\h*VALUE\h+"ProductName",\h*"OpenI2Pd"$/mx;
    launcher_error('Windows company name')
      unless $version =~ /^\h*VALUE\h+"CompanyName",\h*"OpenI2Pd"$/mx;
    launcher_error('Windows file description')
      unless $version =~ $description_pattern;
    return;
}

sub has_line_sequence {
    my ( $text, $patterns ) = @_;
    my @lines = split /\n/x, $text, -1;
    my $last_start = @lines - @$patterns;
    for my $start ( 0 .. $last_start ) {
        my $matched = 1;
        for my $offset ( 0 .. $#$patterns ) {
            if ( $lines[ $start + $offset ] !~ $patterns->[$offset] ) {
                $matched = 0;
                last;
            }
        }
        return 1 if $matched;
    }
    return 0;
}

sub check_windows_optional_resource {
    my ( $rel, $spec ) = @_;
    my ( $description, $original, $internal, $define, $ico ) = @$spec;
    my $text = launcher_source($rel);
    launcher_error("$rel product name")
      unless $text =~ /^\h*VALUE\h+"ProductName",\h*"OpenI2Pd"$/mx;
    launcher_error("$rel company name")
      unless $text =~ /^\h*VALUE\h+"CompanyName",\h*"OpenI2Pd"$/mx;
    launcher_error("$rel file description")
      unless $text =~ /^\h*VALUE\h+"FileDescription",\h*"\Q$description\E"$/mx;
    launcher_error("$rel original filename")
      unless $text =~ /^\h*VALUE\h+"OriginalFilename",\h*"\Q$original\E"$/mx;
    launcher_error("$rel internal name")
      unless $text =~ /^\h*VALUE\h+"InternalName",\h*"\Q$internal\E"$/mx;

    my $mainicon = qr/^\h*MAINICON\h+ICON\h+/mx;
    my @icon_block = (
        qr/^\#if\h+defined\(\Q$define\E\)\h*$/mx,
        qr/$mainicon"\Q$ico\E"\h*$/mx,
        qr/^\h*\#else\h*$/mx,
        qr/$mainicon"openi2pd\.ico"\h*$/mx,
        qr/^\h*\#endif\h*$/mx,
    );
    launcher_error("$rel icon fallback")
      unless has_line_sequence( $text, \@icon_block );
    return;
}

sub check_windows_optional_resources {
    my %optional_resources = (
        'Win32/ResourceTui.rc2' => [
            'OpenI2Pd terminal user interface', 'i2pd-tui.exe',
            'i2pd-tui', 'I2PD_APP_ICON_TUI', 'openi2pd-tui.ico',
        ],
        'Win32/ResourceMail.rc2' => [
            'OpenI2Pd mail client', 'i2pd-mail.exe',
            'i2pd-mail', 'I2PD_APP_ICON_MAIL', 'openi2pd-mail.ico',
        ],
        'Win32/ResourceIrc.rc2' => [
            'OpenI2Pd IRC client', 'i2pd-irc.exe',
            'i2pd-irc', 'I2PD_APP_ICON_IRC', 'openi2pd-irc.ico',
        ],
    );
    for my $rel ( sort keys %optional_resources ) {
        check_windows_optional_resource( $rel, $optional_resources{$rel} );
    }
    return;
}

sub check_windows_installer_identity {
    my ( $setup, $settings ) = @_;
    # These are upgrade identities. The directory and artifact retain
    # their historical spelling even when visible labels change.
    my %identity = (
        AppID                => '{{09F80FCB-ED87-4A5E-8539-16C38DFEC7F8}',
        AppName              => '{#I2Pd_AppName}',
        DefaultDirName       => '{pf}\Open I2Pd',
        DefaultGroupName     => 'OpenI2Pd',
        OutputBaseFilename   => 'setup_open-i2pd_v{#I2Pd_TextVer}',
        UninstallDisplayIcon => '{app}\i2pd.exe',
    );
    my $publisher = 'OpenI2Pd contributors';
    my $publisher_pattern =
      qr/^\#define\h+I2Pd_Publisher\h+"\Q$publisher\E"$/mx;
    launcher_error('installer product name')
      unless $setup =~ /^\#define\h+I2Pd_AppName\h+"OpenI2Pd"$/mx;
    launcher_error('installer publisher')
      unless $setup =~ $publisher_pattern;
    for my $key ( sort keys %identity ) {
        launcher_error("installer $key")
          unless ( $settings->{$key} // '' ) eq $identity{$key};
    }
    launcher_error('installer icon')
      unless ( $settings->{SetupIconFile} // '' ) eq '..\Win32\openi2pd.ico';
    return;
}

sub check_windows_installer_icon_block {
    my ( $setup, $kind, $spec ) = @_;
    my ( $ico, $var, $has ) = @$spec;
    my $probe    = 'AddBackslash(SourcePath) + "..\\Win32\\' . $ico . '"';
    my $distinct = '{app}\\' . $ico;
    my $fallback = '{app}\\i2pd.exe';
    my $define   = qr/^\h*\#define\h+/mx;
    my $ending   = qr/\h*$/mx;
    my @selection_block = (
        qr/^\#ifexist\h+\Q$probe\E\h*$/mx,
        qr/$define\Q$var\E\h+"\Q$distinct\E"$ending/mx,
        qr/$define\Q$has\E$ending/mx,
        qr/^\#else$ending/mx,
        qr/$define\Q$var\E\h+"\Q$fallback\E"$ending/mx,
        qr/^\#endif$ending/mx,
    );
    launcher_error("installer $kind icon fallback")
      unless has_line_sequence( $setup, \@selection_block );
    my $source_line =
      "Source: ..\\Win32\\$ico; DestDir: {app}; DestName: $ico; Flags: ignoreversion";
    my @source_block = (
        qr/^\#ifdef\h+\Q$has\E\h*$/mx,
        qr/^\h*\Q$source_line\E\h*$/mx,
        qr/^\#endif\h*$/mx,
    );
    launcher_error("installer $kind icon source")
      unless has_line_sequence( $setup, \@source_block );
    return;
}

sub check_windows_installer_icons {
    my ($setup) = @_;
    my %installer_icons = (
        TUI  => [ 'openi2pd-tui.ico',  'I2Pd_TuiIcon',  'I2Pd_HasTuiIcon' ],
        Mail => [ 'openi2pd-mail.ico', 'I2Pd_MailIcon', 'I2Pd_HasMailIcon' ],
        IRC  => [ 'openi2pd-irc.ico',  'I2Pd_IrcIcon',  'I2Pd_HasIrcIcon' ],
    );
    for my $kind ( sort keys %installer_icons ) {
        check_windows_installer_icon_block(
            $setup, $kind, $installer_icons{$kind}
        );
    }
    my %expected_ico = map { $_->[0] => 1 } values %installer_icons;
    while ( $setup =~ /\.\.\\Win32\\(openi2pd-[A-Za-z0-9_-]+\.ico)/gx ) {
        my $ico = $1;
        launcher_error("unexpected Win32 icon reference $ico")
          unless $expected_ico{$ico};
    }
    return;
}

sub check_windows_installer_languages {
    my ( $setup, $languages ) = @_;
    my $english = 'Name: "en"; MessagesFile: "compiler:Default.isl"';
    launcher_error('installer English fallback')
      unless ( $languages->[0] // '' ) eq $english;
    launcher_error('installer UTF-8 guard')
      unless $setup =~ /^\Q$english\E\s+\#if\h+PREPROCVER\h+>=\h+0x06030000$/mx
      && $setup =~ /^\#endif\s+\[CustomMessages\]$/mx;
    check_windows_languages( $setup, $languages );
    return;
}

sub check_windows_launchers {
    check_windows_core_resources();
    check_windows_optional_resources();

    # Inspect literal source entries. Only ISCC can confirm which
    # language files exist and which preprocessor branches apply.
    my $setup = launcher_source('build/win_installer.iss');
    my ( $settings, $messages, $icons, $languages ) =
      parse_windows_installer($setup);
    check_windows_installer_identity( $setup, $settings );
    check_windows_shortcuts( $icons, $messages );
    check_windows_installer_icons($setup);
    if ( index( $icons->{'OpenI2Pd Manual'} // '',
            'Parameters: """{app}\openi2pd.chm"""' ) < 0 )
    {
        launcher_error('manual shortcut target');
    }
    check_windows_installer_languages( $setup, $languages );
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

    # Explicit canonical aliases must stay byte-identical to their master.
    my %aliases = (
        'logo-vertical.svg' => 'logo.svg',
        'symbol-dark.svg'    => 'symbol.svg',
    );
    for my $alias ( sort keys %aliases ) {
        my $alias_path = File::Spec->catfile(
            $root, 'assets', 'branding', $alias
        );
        my $master_path = File::Spec->catfile(
            $root, 'assets', 'branding', $aliases{$alias}
        );
        next unless -f $alias_path && -f $master_path;
        if ( file_hash($alias_path) ne file_hash($master_path) ) {
            print STDERR
"assets/branding/$alias must alias assets/branding/$aliases{$alias}\n";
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

sub read_rel_text {
    my ($rel) = @_;
    my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
    if ( !-f $path ) {
        print STDERR "cannot read $rel\n";
        $failed++;
        return;
    }
    open my $fh, '<', $path
      or do { print STDERR "open $rel: $!\n"; $failed++; return };
    local $/ = undef;
    my $text = <$fh>;
    close $fh;
    return $text;
}

sub collect_branding_svgs {
    my @svgs;
    my $branding_dir = File::Spec->catdir( $root, 'assets', 'branding' );
    if ( -d $branding_dir ) {
        File::Find::find(
            {   no_chdir => 1,
                wanted   => sub {
                    my $path = $File::Find::name;
                    if ( -l $path ) {
                        print STDERR "symlink in assets/branding: $path\n";
                        $failed++;
                        return;
                    }
                    return unless -f $path && $path =~ / [.]svg $/ix;
                    my $rel = File::Spec->abs2rel( $path, $root );
                    $rel =~ s{ \\ }{/}gx;
                    push @svgs, $rel;
                    return;
                }
            },
            $branding_dir
        );
    }
    push @svgs, 'contrib/artwork/open-i2pd-icon.svg';
    return @svgs;
}

sub check_svg_forbidden_content {
    my ( $rel, $text, $forbidden ) = @_;
    for my $pair (@$forbidden) {
        my ( $pattern, $label ) = @$pair;
        if ( $text =~ $pattern ) {
            print STDERR "$rel contains forbidden $label\n";
            $failed++;
        }
    }
    return;
}

sub check_svg_structure {
    my ( $rel, $text ) = @_;
    my $roots = () = $text =~ /<svg\b/ix;
    my $svg_open = qr/<svg\b[^>]*/ix;
    my $xmlns_attr = qr/xmlns\s*=\s*["']/ix;
    my $svg_ns = qr/http:\/\/www\.w3\.org\/2000\/svg["']/ix;
    my $svg_namespace = qr/$svg_open $xmlns_attr $svg_ns/ix;
    my $shape_a = qr/<(?:path|rect|circle)\b/ix;
    my $shape_b = qr/<(?:ellipse|line)\b/ix;
    my $shape_c = qr/<(?:polyline|polygon)\b/ix;
    my $shape_tag = qr/$shape_a|$shape_b|$shape_c/ix;
    my $has_namespace = $text =~ $svg_namespace;
    my $has_viewbox = $text =~ / viewBox\s*=\s*["'] [^"']+ ["'] /ix;
    my $has_shape = $text =~ $shape_tag;
    if (   $roots != 1
        || $text !~ m{ </svg> }ix
        || !$has_viewbox
        || !$has_namespace
        || !$has_shape )
    {
        print STDERR
          "$rel is not a standalone SVG vector document with a viewBox\n";
        $failed++;
    }
    return;
}

sub check_svg_colors {
    my ( $rel, $text ) = @_;
    while ( $text =~ /\b(fill|stroke)\s*=\s*["']([^"']*)["']/gix ) {
        my ( $attr, $value ) = ( $1, $2 );
        next if $value eq 'none';
        my ( $rgb, $alpha );
        if ( $value =~ /^ \# ([0-9A-Fa-f]{6}) (?: ([0-9A-Fa-f]{2}) )? $/x ) {
            ( $rgb, $alpha ) = ( uc $1, $2 );
        }
        else {
            print STDERR "$rel has non-palette $attr value $value\n";
            $failed++;
            next;
        }
        if ( defined $alpha && $alpha ne 'FF' ) {
            print STDERR "$rel has non-opaque SVG $attr alpha in $value\n";
            $failed++;
            next;
        }
        my $hex = "#$rgb";
        if ( !$canonical{$hex} ) {
            print STDERR
              "$rel contains non-canonical SVG $attr $hex\n";
            $failed++;
        }
    }
    return;
}

sub check_svg_security_all {
    my $active_a = qr/<(?:a|animate|animateMotion)\b/ix;
    my $active_b = qr/<(?:animateTransform|set|feImage)\b/ix;
    my $active_c = qr/<(?:iframe|object|embed)\b/ix;
    my $active_svg = qr/$active_a|$active_b|$active_c/ix;
    my @forbidden = (
        [ qr/<script\b/ix,                 '<script>' ],
        [ qr/<text\b/ix,                   '<text>' ],
        [ qr/<image\b/ix,                  '<image>' ],
        [ qr/<foreignObject\b/ix,          '<foreignObject>' ],
        [ qr/<style\b/ix,                  '<style>' ],
        [ qr/<linearGradient\b/ix,         '<linearGradient>' ],
        [ qr/<radialGradient\b/ix,         '<radialGradient>' ],
        [ qr/\bstyle\s*=/ix,               'style attribute' ],
        [ qr/(?:\s|["'])on[a-z]+\s*=/ix,   'event handler' ],
        [ qr/\bdata:/ix,                   'data URI' ],
        [ qr/\@font-face/ix,               '@font-face' ],
        [ qr/font-family/ix,               'font-family' ],
        [ qr/\b(?:xlink:)?href\s*=\s*["'](?!\#)/ix,
            'non-fragment href' ],
        [ qr/url\(\s*["']?(?!\#)/ix,       'non-fragment url()' ],
        [ qr/<\?xml-stylesheet/ix,         'xml-stylesheet' ],
        [ $active_svg,                     'active or embedded SVG element' ],
        [ qr/<!DOCTYPE/ix,                 'DOCTYPE' ],
        [ qr/<!ENTITY/ix,                  'ENTITY' ],
        [ qr/javascript:/ix,               'javascript:' ],
    );
    my @svgs = collect_branding_svgs();
    for my $rel ( sort @svgs ) {
        my $path = File::Spec->catfile( $root, split m{ / }x, $rel );
        next unless -f $path;
        open my $fh, '<', $path
          or do { print STDERR "open $rel: $!\n"; $failed++; next };
        local $/ = undef;
        my $text = <$fh>;
        close $fh;
        check_svg_forbidden_content( $rel, $text, \@forbidden );
        check_svg_structure( $rel, $text );
        check_svg_colors( $rel, $text );
    }
    return;
}

sub walk_json_hex {
    my ( $rel, $node ) = @_;
    if ( ref $node eq 'HASH' ) {
        walk_json_hex( $rel, $node->{$_} ) for sort keys %$node;
        return;
    }
    if ( ref $node eq 'ARRAY' ) {
        walk_json_hex( $rel, $_ ) for @$node;
        return;
    }
    return if !defined $node || ref $node;
    while ( $node =~ / \# ([0-9A-Fa-f]+) \b /gx ) {
        my $digits = $1;
        if ( length($digits) != 6 ) {
            print STDERR "$rel has invalid hex colour #$digits\n";
            $failed++;
            next;
        }
        my $hex = '#' . uc $digits;
        if ( !$canonical{$hex} ) {
            print STDERR "$rel contains non-canonical colour $hex\n";
            $failed++;
        }
    }
    return;
}

sub decode_json_rel {
    my ($rel) = @_;
    my $text = read_rel_text($rel);
    return unless defined $text;
    my $data = eval { JSON::PP->new->utf8->decode($text) };
    if ($@) {
        print STDERR "$rel is not valid JSON\n";
        $failed++;
        return;
    }
    return $data;
}

my @required_semantic_roles = qw(
  primary on-primary primary-container on-primary-container
  secondary on-secondary secondary-container on-secondary-container
  tertiary on-tertiary tertiary-container on-tertiary-container
  accent background on-background surface on-surface
  surface-variant on-surface-variant
  surface-container surface-container-lowest surface-container-low
  surface-container-high surface-container-highest
  outline outline-variant text text-muted focus selected selection disabled
  success warning error on-error error-container on-error-container
  information upload download
  connecting connected disconnected degraded verified encrypted unverified
  ic-launcher-background chart-download chart-upload chart-grid
);

my @required_themes = qw(light dark high-contrast oled);

sub check_palette_brand {
    my ( $palette_rel, $palette ) = @_;
    my %core = (
        'openi2pd-teal'  => '#00B2B4',
        'openi2pd-blue'  => '#078DE4',
        'openi2pd-navy'  => '#162737',
        'openi2pd-white' => '#FFFFFF',
    );
    if ( ref $palette->{brand} ne 'HASH' ) {
        print STDERR "$palette_rel is missing the brand palette\n";
        $failed++;
        return;
    }
    for my $name ( sort keys %core ) {
        my $value = $palette->{brand}{$name};
        if ( !defined $value || uc($value) ne $core{$name} ) {
            print STDERR
              "$palette_rel brand token $name must be $core{$name}\n";
            $failed++;
        }
    }
    return;
}

sub check_palette_role_kinds {
    my ( $palette_rel, $palette ) = @_;
    my $kinds = $palette->{roleKinds};
    if (   ref $kinds ne 'HASH'
        || ref $kinds->{brandGraphicAccents} ne 'ARRAY'
        || ref $kinds->{functionalRoles} ne 'ARRAY' )
    {
        print STDERR
"$palette_rel must distinguish brand graphic accents from functional roles\n";
        $failed++;
    }
    return;
}

sub check_palette_themes {
    my ( $palette_rel, $palette ) = @_;
    my $themes = $palette->{themes};
    if ( ref $themes ne 'HASH' ) {
        print STDERR "$palette_rel is missing required theme sets\n";
        $failed++;
        return;
    }
    for my $theme (@required_themes) {
        my $tokens = $themes->{$theme};
        if ( ref $tokens ne 'HASH' ) {
            print STDERR "$palette_rel is missing $theme theme\n";
            $failed++;
            next;
        }
        for my $role (@required_semantic_roles) {
            if ( !exists $tokens->{$role} ) {
                print STDERR
                  "$palette_rel missing $theme semantic role $role\n";
                $failed++;
            }
            elsif ( ref $tokens->{$role}
                || $tokens->{$role} !~ /^ \# [0-9A-Fa-f]{6} $/x )
            {
                print STDERR
                  "$palette_rel has invalid $theme semantic role $role\n";
                $failed++;
            }
        }
    }
    return;
}

sub check_palette_css {
    my ( $css_rel, $css ) = @_;
    for my $role (@required_semantic_roles) {
        my $count = () = $css =~ /--oi-\Q$role\E\s*:/gx;
        if ( $count < scalar @required_themes ) {
            print STDERR
              "$css_rel must define --oi-$role for every required theme\n";
            $failed++;
        }
    }
    my %theme_selector = (
        'high-contrast' => ':root[data-theme="high-contrast"]',
        'oled'          => ':root[data-theme="oled"]',
    );
    for my $theme ( sort keys %theme_selector ) {
        my $needle = $theme_selector{$theme};
        if ( index( $css, $needle ) < 0 ) {
            print STDERR
              "$css_rel must define the $theme theme block ($needle)\n";
            $failed++;
        }
    }
    return;
}

sub check_token_groups {
    my ( $tokens_rel, $tokens ) = @_;
    my @groups = qw(
      colors typography spacing dimensions shapes borders elevation
      motion interactiveStates semanticRoles iconography platformMappings
    );
    for my $key (@groups) {
        if ( !exists $tokens->{$key} ) {
            print STDERR "$tokens_rel missing $key tokens\n";
            $failed++;
        }
    }
    return;
}

sub check_token_theme_role {
    my ( $tokens_rel, $context ) = @_;
    my $tokens_for_theme = $context->{tokens};
    my $palette_theme    = $context->{palette_theme};
    my $theme            = $context->{theme};
    my $role             = $context->{role};
    if ( !exists $tokens_for_theme->{$role} ) {
        print STDERR "$tokens_rel missing $theme role $role\n";
        $failed++;
        return;
    }
    my $value = $tokens_for_theme->{$role};
    if ( ref $value || $value !~ /^ \# [0-9A-Fa-f]{6} $/x ) {
        print STDERR "$tokens_rel has invalid $theme role $role\n";
        $failed++;
        return;
    }
    if ( ref $palette_theme eq 'HASH'
        && defined $palette_theme->{$role}
        && uc($value) ne uc( $palette_theme->{$role} ) )
    {
        print STDERR
          "$tokens_rel $theme role $role differs from palette.json\n";
        $failed++;
    }
    return;
}

sub check_token_themes {
    my ( $tokens_rel, $tokens, $palette ) = @_;
    my $token_themes = $tokens->{colors} && ref $tokens->{colors} eq 'HASH'
      ? $tokens->{colors}->{themes} : undef;
    if ( ref $token_themes ne 'HASH' ) {
        print STDERR "$tokens_rel missing colour theme tokens\n";
        $failed++;
        return;
    }
    for my $theme (@required_themes) {
        my $tokens_for_theme = $token_themes->{$theme};
        if ( ref $tokens_for_theme ne 'HASH' ) {
            print STDERR "$tokens_rel missing $theme colour tokens\n";
            $failed++;
            next;
        }
        my $palette_theme;
        if ( ref $palette eq 'HASH'
            && ref $palette->{themes} eq 'HASH'
            && ref $palette->{themes}{$theme} eq 'HASH' )
        {
            $palette_theme = $palette->{themes}{$theme};
        }
        for my $role (@required_semantic_roles) {
            check_token_theme_role(
                $tokens_rel,
                {   tokens        => $tokens_for_theme,
                    palette_theme => $palette_theme,
                    theme         => $theme,
                    role          => $role,
                }
            );
        }
    }
    return;
}

sub check_iconography_metadata {
    my ( $tokens_rel, $tokens ) = @_;
    my $iconography = $tokens->{iconography};
    if ( ref $iconography ne 'HASH' ) {
        print STDERR "$tokens_rel has invalid iconography metadata\n";
        $failed++;
        return;
    }
    my $canonical_icons = $iconography->{canonical};
    if (   ref $canonical_icons ne 'HASH'
        || !defined $canonical_icons->{viewBox}
        || !defined $canonical_icons->{strokeWidth}
        || ( $canonical_icons->{lineCap} // '' ) ne 'round'
        || ( $canonical_icons->{lineJoin} // '' ) ne 'round'
        || ref $canonical_icons->{semanticSet} ne 'ARRAY' )
    {
        print STDERR
          "$tokens_rel iconography canonical metadata is incomplete\n";
        $failed++;
        return;
    }
    my %have = map { $_ => 1 } @{ $canonical_icons->{semanticSet} };
    for my $icon (@semantic_icons) {
        if ( !$have{$icon} ) {
            print STDERR
              "$tokens_rel iconography semanticSet missing $icon\n";
            $failed++;
        }
    }
    return;
}

sub check_token_assets {
    my $palette_rel = 'assets/branding/colors/palette.json';
    my $palette     = decode_json_rel($palette_rel);
    if ( ref $palette eq 'HASH' ) {
        check_palette_brand( $palette_rel, $palette );
        check_palette_role_kinds( $palette_rel, $palette );
        check_palette_themes( $palette_rel, $palette );
        walk_json_hex( $palette_rel, $palette );
    }
    elsif ( defined $palette ) {
        print STDERR "$palette_rel must contain a JSON object\n";
        $failed++;
    }

    my $css_rel = 'assets/branding/colors/palette.css';
    my $css     = read_rel_text($css_rel);
    check_palette_css( $css_rel, $css ) if defined $css;

    my $tokens_rel = 'assets/branding/design-tokens.json';
    my $tokens     = decode_json_rel($tokens_rel);
    if ( ref $tokens eq 'HASH' ) {
        check_token_groups( $tokens_rel, $tokens );
        check_token_themes( $tokens_rel, $tokens, $palette );
        check_iconography_metadata( $tokens_rel, $tokens );
        walk_json_hex( $tokens_rel, $tokens );
    }
    elsif ( defined $tokens ) {
        print STDERR "$tokens_rel must contain a JSON object\n";
        $failed++;
    }
    return;
}

sub check_css_literals {
    my ($rel) = @_;
    my $text = read_rel_text($rel);
    return unless defined $text;
    my $count = 0;
    while ( $text =~ /\#([0-9A-Fa-f]+)/gx ) {
        my $digits = $1;
        $count++;
        if ( length($digits) != 6 ) {
            print STDERR "$rel contains non-six-digit CSS colour #$digits\n";
            $failed++;
            next;
        }
        my $hex = '#' . uc $digits;
        if ( !$canonical{$hex} ) {
            print STDERR "$rel contains non-canonical CSS colour $hex\n";
            $failed++;
        }
    }
    if ( $count == 0 ) {
        print STDERR "$rel contains no palette values\n";
        $failed++;
    }
    return;
}

check_svg_security_all();
check_token_assets();
check_css_literals('docs/stylesheets/brand.css');
check_css_literals('assets/branding/colors/palette.css');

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

sub tree_files {
    my ($base_rel) = @_;
    my $base = File::Spec->catdir( $root, split m{ / }x, $base_rel );
    my %files;
    return %files unless -d $base;
    File::Find::find(
        {   no_chdir => 1,
            wanted   => sub {
                my $path = $File::Find::name;
                my $rel  = File::Spec->abs2rel( $path, $base );
                return if $rel eq '.';
                $rel =~ s{ \\ }{/}gx;
                if ( -l $path ) {
                    print STDERR "symlink in $base_rel: $rel\n";
                    $failed++;
                    return;
                }
                if ( -d _ ) {
                    return;
                }
                if ( -f _ ) {
                    $files{$rel} = $path;
                    return;
                }
                print STDERR "unsafe entry in $base_rel: $rel\n";
                $failed++;
                return;
            }
        },
        $base
    );
    return %files;
}

sub check_mirrors {

    # Compare the complete recursive inventories in both directions.
    my %canonical_files = tree_files('assets/branding');
    my %mirror_files    = tree_files('docs/assets/branding');
    for my $rel ( sort keys %canonical_files ) {
        if ( !exists $mirror_files{$rel} ) {
            print STDERR "docs/assets/branding/$rel is missing\n";
            $failed++;
            next;
        }
        if ( file_hash( $canonical_files{$rel} )
            ne file_hash( $mirror_files{$rel} ) )
        {
            print STDERR
              "docs/assets/branding/$rel differs from assets/branding/$rel\n";
            $failed++;
        }
    }
    for my $rel ( sort keys %mirror_files ) {
        if ( !exists $canonical_files{$rel} ) {
            print STDERR
              "docs/assets/branding/$rel is not present in assets/branding\n";
            $failed++;
        }
    }
    for my $guide (
        qw(BRAND-GUIDELINES.md DESIGN-SYSTEM.md ICONOGRAPHY.md) )
    {
        my $design = File::Spec->catfile(
            $root, 'docs', 'design', $guide );
        my $canonical_guide = File::Spec->catfile(
            $root, 'assets', 'branding', 'guidelines', $guide );
        if ( !-f $design || !-f $canonical_guide ) {
            print STDERR "guideline copy missing: $guide\n";
            $failed++;
        }
        elsif ( file_hash($design) ne file_hash($canonical_guide) ) {
            print STDERR
              "docs/design/$guide differs from assets/branding/guidelines/$guide\n";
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

the desktop entry or Windows shortcuts lose their localized `OpenI2Pd`
labels, target the wrong executable, drop the application icon, product name,
publisher or PE identity, or reference an unexpected shortcut, icon or
installer fallback;

=item *

a required asset is missing (canonical SVG variants, the wordmark, app and
semantic icon sets, the GitHub artwork sources, machine-readable palette and
design tokens, the known terminal and guideline assets, the MkDocs mirror
under F<docs/assets/branding/>, the Windows ICO and resource scripts, the
Android adaptive-icon descriptors, or the branding pages);

=item *

the recursive F<assets/branding/> and F<docs/assets/branding/> inventories
differ, a mirror file is missing or byte-different, or an extra mirror file
exists;

=item *

an SVG is not a standalone self-contained vector document, embeds a raster
image, a font, style, gradient, script content, a remote reference, a
foreignObject or plain text, or uses a fill/stroke value outside the
canonical palette;

=item *

F<logo-vertical.svg> or F<symbol-dark.svg> stops being the documented
byte-identical alias of F<logo.svg> or F<symbol.svg>;

=item *

F<assets/branding/colors/palette.json>, F<assets/branding/colors/palette.css>
or F<assets/branding/design-tokens.json> is missing, malformed or omits a
required light, dark, high-contrast or OLED semantic role or token group, or a
CSS file contains a non-canonical or non-six-digit colour literal;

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

a canonical SVG or the MkDocs mirror drifted (byte-identical copies expected;
F<logo-vertical.svg> aliases F<logo.svg>, F<symbol-dark.svg> aliases
F<symbol.svg>, and F<contrib/artwork/open-i2pd-icon.svg> remains the legacy
alias of F<symbol.svg>).

=back

All problems are collected before the exit status is decided, so one run
reports the complete set instead of stopping at the first defect.

=head1 FILE FORMATS

The canonical palette is read from the Markdown tables in
F<assets/branding/colors.md>: a row whose second column is a six-digit hex
value declares a token. Brand SVG C<fill> and C<stroke> values, JSON palette
and design-token hex literals, CSS colour literals and Android
C<android:fillColor> values must resolve to one of those tokens; an opaque
C<#AARRGGBB> spelling is normalised to the same token. Generic Android UI
action icons are deliberately not checked because they use a theme tint, not
a brand colour.

F<assets/branding/colors/palette.json> and F<assets/branding/colors/palette.css>
must provide every required light, dark, high-contrast and OLED semantic role,
while F<assets/branding/design-tokens.json> must provide the colour, typography,
spacing, dimension, shape, border, elevation, motion, interaction, semantic,
iconography and platform-mapping groups. JSON is parsed with core JSON::PP.
The mirror sync helper is F<tools/scripts/sync-branding-assets.sh>; this
validator never runs it.

=head1 OUTPUT AND EXIT STATUS

Each defect is printed on STDERR. The full check also prints the
failure count. Exit 0 with a one-line summary on STDOUT when clean,
1 when any defect was found. An unresolved ROOT or a missing branding
directory in a full check aborts through C<die> (typically status 255).

=head1 DEPENDENCIES

Core Perl only (strict, warnings, File::Spec, Cwd, Carp, Digest::SHA,
Encode, File::Find, FindBin, JSON::PP, 5.016). No SVG renderer, image
library or MkDocs run is involved.

=head1 SECURITY AND PORTABILITY

Read-only and offline: nothing is written or fetched, SVG content is never
rendered or executed, JSON is parsed only as data, and every digest is
computed locally. Symlinks and non-regular entries in the branding trees are
rejected. The OpenBSD base interpreter provides all dependencies.
