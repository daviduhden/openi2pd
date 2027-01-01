#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check i18n catalogs.
#
# Compile-free contract for the native Spanish, Russian and Simplified
# Chinese catalogs.
#
# It verifies key parity, placeholder and edge-space parity,
# UTF-8/locale hygiene, plural-form arity, that every translatable
# source literal and plural key has an entry, that protected command/
# option literals remain verbatim, and that protocol/configuration
# identifiers are never translated.
#
# It never compiles, runs a binary or writes a file.
#
# usage: check-i18n-catalogs.pl [--root DIR]

use strict;
use warnings;
use 5.016;
use Carp         qw(croak);
use Getopt::Long qw(GetOptions);
use File::Spec;
use File::Basename qw(dirname);
use Cwd            ();

my $root = Cwd::abs_path(
    File::Spec->catdir( dirname( File::Spec->rel2abs($0) ), '..' ) );
GetOptions( 'root=s' => \$root ) or usage(2);
$root = Cwd::abs_path($root);
usage(2) unless defined $root && -d $root;

my @catalogs = (
    {
        name => 'es',
        path => File::Spec->catfile( $root, 'i18n', 'Spanish.cpp' )
    },
    {
        name => 'ru',
        path => File::Spec->catfile( $root, 'i18n', 'Russian.cpp' )
    },
    {
        name => 'zh',
        path => File::Spec->catfile( $root, 'i18n', 'ChineseSimplified.cpp' )
    },
);
my @sources = map { File::Spec->catfile( $root, split m{ / }x, $_ ) } (
    'tui/main.cpp',         'libi2pd_client/HTTPProxy.cpp',
    'daemon/Daemon.cpp',    'tools/autoconf_i2pd.cpp',
    'tui/TerminalUnix.cpp', 'tui/TerminalWin32.cpp',
    'tui/Commands.h',       'Win32/Win32App.cpp',
    'Win32/DaemonWin32.cpp'
);

# Harvest optional applications independently of the local build flags.
# Minimal fixtures may omit both directories.
my @optional_sources =
  map { File::Spec->catfile( $root, split m{ / }x, $_ ) } ( 'mail/main.cpp', 'irc/main.cpp' );

my @errors;

sub fail {
    my @parts = @_;
    return push @errors, join( '', @parts ) . "\n";
}

sub usage {
    my ($code) = @_;
    print STDERR "usage: $0 [--root DIR]\n";
    exit $code;
}

sub read_file {
    my ($path) = @_;
    open my $fh, '<:raw', $path or croak "open $path: $!";
    local $/ = undef;
    local $! = 0;
    my $text = <$fh>;
    croak "read $path: $!" if $!;
    close $fh or croak "close $path: $!";
    return $text // '';
}

sub unescape {
    my ($value) = @_;

    # Decode the C++ escape sequences in one left-to-right pass. Ordered
    # global substitutions cannot be correct: replacing "\n" first turns
    # the literal "\\n" (a backslash and an 'n') into a newline, so an
    # escaped key collides with the key that really carries a newline.
    my %decode = ( n => "\n", r => "\r", t => "\t", '"' => '"', '\\' => '\\' );
    $value =~ s/ \\([nrt"\\]) /$decode{$1}/gex;
    return $value;
}

sub forbidden_control {
    my ($value) = @_;

    # C0/DEL controls except layout tab/newline/CR are terminal hazards;
    # UTF-8 C1 controls (U+0080..U+009F) include the old 8-bit CSI.
    return 1 if $value =~ / [\x00-\x08\x0B\x0C\x0E-\x1F\x7F] /x;
    return 1 if $value =~ / \xC2[\x80-\x9F] /x;
    return 1 if $value =~ / \xD8\x9C /x;
    return 1 if $value =~ / \xE2\x80[\x8E\x8F\xA8-\xAE] /x;
    return 1 if $value =~ / \xE2\x81[\xA6-\xA9] /x;
    return 0;
}

sub protected_literals {
    my ($key) = @_;
    my @tokens;
    while ( $key =~ / ( --[a-z][a-z0-9-]* ) /gx ) {
        push @tokens, $1;
    }
    for my $word (qw(YES SHUTDOWN RESTART)) {
        push @tokens, $word if $key =~ / \b \Q$word\E \b /x;
    }
    if ( $key =~ / \b ON \b .* \b OFF \b /x ) {
        push @tokens, 'ON', 'OFF';
    }
    # The display name OpenI2Pd must stay verbatim in translated product
    # strings. Lowercase openi2pd remains protected for technical paths
    # such as .openi2pd-state and .openi2pd-mail.part.
    for my $literal (
        'public|private', '[save]', 'history-on', 'history-off',
        'OpenI2Pd', 'openi2pd',
        q{'close'}, q{'ask'}, q{'minimize'}, q{'exit'}
      )
    {
        push @tokens, $literal if index( $key, $literal ) >= 0;
    }
    my %seen;
    return grep { !$seen{$_}++ } @tokens;
}

sub protected_literal_present {
    my ( $value, $literal ) = @_;

    # A flag such as --lang must not match a longer spelling such as
    # --language; uppercase prompt commands are whole words too.
    if ( $literal =~ / \A -- /x ) {
        return $value =~ / (?<![A-Za-z0-9-]) \Q$literal\E (?![A-Za-z0-9-]) /x
          ? 1
          : 0;
    }
    if ( $literal =~ / \A (?: YES | SHUTDOWN | RESTART | ON | OFF | OpenI2Pd | openi2pd ) \z /x ) {
        return $value =~ / (?<![A-Za-z0-9_]) \Q$literal\E (?![A-Za-z0-9_]) /x
          ? 1
          : 0;
    }
    return index( $value, $literal ) >= 0 ? 1 : 0;
}

sub parse_strings {
    my ( $text, $path ) = @_;
    my $start = index( $text, 'static const LocaleStrings strings {' );
    fail("$path has no LocaleStrings table") if $start < 0;

    # The singular table ends where the plural map begins. Parsing stays
    # textual on purpose: the checker must run without a C++ compiler.
    my $end = index( $text, 'static const std::map', $start );
    $end = length($text) if $end < 0;
    my $block = substr( $text, $start, $end - $start );
    my %strings;
    my $literal     = qr/ "(?: [^"\\] | \\. )*" /x;
    my $literal_run = qr/ ( (?: $literal \s* )+ ) /x;
    while ( $block =~ / \{ \s* $literal_run \s* , \s* $literal_run \s* \} /gx )
    {

        # A nested match below resets $1/$2, so snapshot both literal
        # runs before extracting the individual string fragments from
        # them.
        my ( $key_run, $value_run ) = ( $1, $2 );
        my @key_parts   = $key_run   =~ / " ( (?: [^"\\] | \\. )* ) " /gx;
        my @value_parts = $value_run =~ / " ( (?: [^"\\] | \\. )* ) " /gx;
        my ( $key, $value ) = (
            unescape( join( '', @key_parts ) ),
            unescape( join( '', @value_parts ) )
        );
        fail("duplicate key in $path: $key") if exists $strings{$key};
        $strings{$key} = $value;
    }
    return \%strings;
}

sub parse_plurals {
    my ($text) = @_;
    my $start = index( $text,
        'static const std::map<std::string, std::vector<std::string>> plurals'
    );
    return {} if $start < 0;
    my $block = substr( $text, $start );
    my $end   = index( $block, '};' );
    $block = substr( $block, 0, $end + 2 ) if $end >= 0;
    my %plurals;
    my $quoted_text = qr/ " ( (?: [^"\\] | \\. )* ) " /x;

    while ( $block =~ / \{ \s* $quoted_text \s* , \s* \{ ([^}]*) \} \s* \} /gx )
    {
        my $key = unescape($1);
        my @forms;
        my $list = $2;
        while ( $list =~ / $quoted_text /gx ) {
            push @forms, unescape($1);
        }
        fail("duplicate plural key: $key") if exists $plurals{$key};
        $plurals{$key} = \@forms;
    }
    return \%plurals;
}

sub placeholders {
    my ($value) = @_;

    # snprintf consumes arguments in order. A sorted multiset would
    # accept %s/%d becoming %d/%s and reinterpret pointers as integers.
    # Consume %% atomically; its second percent must never start a
    # conversion.
    my $position        = qr/ \d+ \$ /x;
    my $flags           = qr/ [-+ 0#]* /x;
    my $field           = qr/ \* (?: $position )? | \d* /x;
    my $length_modifier = qr/ hh | ll | [hljztL] /x;
    my $dimensions      = qr{ ( $field ) (?: \. ( $field ) )? }x;
    my @found;
    my $escaped_percent = 0;

    while ( $value =~ / % /gx ) {
        my $offset = pos($value);
        my $tail   = substr( $value, $offset );
        if ( substr( $tail, 0, 1 ) eq '%' ) {
            ++$escaped_percent;
            pos($value) = $offset + 1;
            next;
        }
        if (
            $tail =~ /
             ^ ( (?: $position )? $flags
                 $dimensions ( $length_modifier )? ([diuoxXfFeEgGaAcspn]) )
             /x
          )
        {
            my ( $directive, $width, $precision, $length, $conversion ) =
              ( $1, $2, $3 // '', $4 // '', $5 );
            fail("positional printf directive is not portable in '$value'")
              if index( $directive, '$' ) >= 0;
            fail("forbidden printf %n directive in '$value'")
              if $conversion eq 'n';
            my $legal_length =
                $conversion =~ / ^ [diuoxXn] $ /x
              ? $length =~ / ^ (?: hh | h | l | ll | j | z | t )? $ /x
              : $conversion =~ / ^ [fFeEgGaA] $ /x ? $length =~ / ^ [lL]? $ /x
              : $conversion =~ / ^ [cs] $ /x       ? $length =~ / ^ l? $ /x
              :                                      $length eq '';
            fail("unsupported printf length in '%$directive'")
              unless $legal_length;
            push @found, 'width:int'     if substr( $width,     0, 1 ) eq '*';
            push @found, 'precision:int' if substr( $precision, 0, 1 ) eq '*';
            push @found, $length . $conversion;
            pos($value) = $offset + length($directive);
            next;
        }

        # A terminal percent or ordinary prose punctuation is literal.
        # Unknown source operands such as %q are never portable formats.
        fail("unsupported printf directive in '$value'")
          if $tail =~
          / ^ (?: $position )? $flags [*\d]* (?: \. [*\d]* )? [A-Za-z] /x;
    }
    return join( ',', @found ) . ";escaped-percent=$escaped_percent";
}

sub valid_utf8 {
    my ($value) = @_;

    # Reject overlong encodings, UTF-16 surrogates and code points above
    # U+10FFFF. The catalogs are compiled as UTF-8 literals and the TUI
    # measures display columns, so an invalid sequence would corrupt
    # output long before any build step noticed it.
    my $continuation        = qr{ [\x80-\xBF] }x;
    my $short               = qr{ [\x00-\x7F] | [\xC2-\xDF]$continuation }x;
    my $three_byte_boundary = qr{ \xE0[\xA0-\xBF] | \xED[\x80-\x9F] }x;
    my $three_bytes         = qr{
        (?: $three_byte_boundary | [\xE1-\xEC\xEE\xEF]$continuation )
        $continuation
    }x;
    my $four_bytes = qr{
        (?: \xF0[\x90-\xBF] | [\xF1-\xF3]$continuation
            | \xF4[\x80-\x8F] ) ${continuation}{2}
    }x;
    return $value !~ / [\x80-\xFF] /x
      || $value   =~ / ^(?: $short | $three_bytes | $four_bytes )*$ /x;
}

sub check_translations {
    my ( $catalog, $strings ) = @_;
    for my $key ( keys %$strings ) {
        my $value = $strings->{$key};
        fail("invalid UTF-8 value for '$key' in $catalog->{path}")
          unless valid_utf8($value);
        fail("empty translation for '$key' in $catalog->{path}")
          if $key ne '' && $value eq '';
        fail("control character in key '$key' in $catalog->{path}")
          if forbidden_control($key);
        fail("control character in value for '$key' in $catalog->{path}")
          if forbidden_control($value);
        my $want = placeholders($key);
        my $got  = placeholders($value);
        fail( "placeholder mismatch for '$key' in $catalog->{path}",
            " ($want != $got)" )
          if $want ne $got;

        # Composition separators are load-bearing on both sides: a
        # lost or added leading/trailing space shifts the next label
        # or prefix into the sentence. Compare the exact runs.
        my ($key_lead)   = $key   =~ / ^ ( [ ]* ) /x;
        my ($value_lead) = $value =~ / ^ ( [ ]* ) /x;
        fail("leading space mismatch for '$key' in $catalog->{path}")
          if $key_lead ne $value_lead;
        my ($key_trail)   = $key   =~ / ( [ ]* ) \z /x;
        my ($value_trail) = $value =~ / ( [ ]* ) \z /x;
        fail("trailing space mismatch for '$key' in $catalog->{path}")
          if $key_trail ne $value_trail;

        # Command words, prompt syntax and CLI flags are typed or
        # passed back verbatim. Translating them produces a prompt the
        # parser rejects.
        for my $literal ( protected_literals($key) ) {
            fail(
"protected literal '$literal' changed for '$key' in $catalog->{path}"
            ) unless protected_literal_present( $value, $literal );
        }
    }
    return;
}

sub load_catalogs {
    for my $catalog (@catalogs) {
        fail("missing catalog $catalog->{path}") unless -f $catalog->{path};
        next                                     unless -f $catalog->{path};
        my $text = read_file( $catalog->{path} );
        fail("BOM in $catalog->{path}")  if index( $text, "\xEF\xBB\xBF" ) >= 0;
        fail("CRLF in $catalog->{path}") if $text =~ / \r\n /x;
        fail("invalid UTF-8 in $catalog->{path}") unless valid_utf8($text);
        my $strings = parse_strings( $text, $catalog->{path} );
        my $plurals = parse_plurals($text);
        $catalog->{strings} = $strings;
        $catalog->{plurals} = $plurals;

        check_translations( $catalog, $strings );

        # A protocol/config identifier must never become a catalog key.
        my $sections = join '|',
          qw(ntcp2 ssu2 httpproxy i2cp torrent privops privsep openbsd log http);
        for my $key ( keys %$strings ) {
            fail("translated identifier '$key' in $catalog->{path}")
              if $key =~ / ^(?: $sections )\. /x
              || $key =~ / ^(?:TORRENT-|ADMIN\ |I2PDTUI\/) /x
              || $key =~ / ^magnet:\? /x;
        }
    }
    return;
}

load_catalogs();

# Key parity between the three catalogs.
my ($first) = @catalogs;
for my $catalog ( @catalogs[ 1 .. $#catalogs ] ) {
    my $a = $catalog->{strings};
    my $b = $first->{strings};
    for my $key ( sort keys %$b ) {
        fail("$catalog->{name} is missing '$key'") unless exists $a->{$key};
    }
    for my $key ( sort keys %$a ) {
        fail("$first->{name} is missing '$key'") unless exists $b->{$key};
    }
}

# Plural arity: Spanish two forms, Russian three, Simplified Chinese
# one.
sub check_plural_forms {
    my %expected = ( es => 2, ru => 3, zh => 1 );
    for my $catalog (@catalogs) {
        my $plurals = $catalog->{plurals};
        my $want    = $expected{ $catalog->{name} };
        for my $key ( sort keys %$plurals ) {
            my $forms = $plurals->{$key};
            fail("control character in plural key in $catalog->{name}")
              if forbidden_control($key);
            fail(   "plural '$key' in $catalog->{name} has "
                  . scalar(@$forms)
                  . " forms, expected $want" )
              if scalar(@$forms) != $want;
            for my $form (@$forms) {
                fail("empty plural form '$key' in $catalog->{name}")
                  if $form eq '';
                fail("control character in plural form in $catalog->{name}")
                  if forbidden_control($form);
                my $source_signature = placeholders($key);
                my $form_signature   = placeholders($form);
                fail(
                    "plural placeholder mismatch for '$key' in $catalog->{name}"
                ) if $source_signature ne $form_signature;
            }
        }
    }
    return;
}

check_plural_forms();

my $basePlurals = $first->{plurals};
for my $catalog ( @catalogs[ 1 .. $#catalogs ] ) {
    my $a = $catalog->{plurals};
    for my $key ( sort keys %$basePlurals ) {
        fail("plural '$key' missing in $catalog->{name}")
          unless exists $a->{$key};
    }
    for my $key ( sort keys %$a ) {
        fail("plural '$key' missing in $first->{name}")
          unless exists $basePlurals->{$key};
    }
}

sub add_literal_run {
    my ( $keys, $run ) = @_;
    return unless defined $run;
    my @parts = $run =~ / "((?:[^"\\]|\\.)*)" /gx;
    $keys->{ unescape( join '', @parts ) } = 1;
    return;
}

# Check only the tray menu. Other translations include HTML entities
# and URLs where an ampersand has no keyboard meaning.
sub check_tray_menu {
    my ( $text, $literal_run ) = @_;
    my %used;
    while ( $text =~ / \bitem \s* \( \s* (ID_\w+) \s* , \s* ([^;]+) ; /gx ) {
        my ( $command, $argument ) = ( $1, $2 );
        my ($run) = $argument =~ / \A tr \s* \( \s* $literal_run \) /x;
        if ( !defined $run ) {
            fail("untranslated Windows menu command $command");
            next;
        }
        my %keys;
        add_literal_run( \%keys, $run );
        my ($key) = keys %keys;
        for my $catalog ( { name => 'en', strings => { $key => $key } }, @catalogs ) {
            my $label = $catalog->{strings}{$key};
            next unless defined $label;
            # Compare letters after decoding. Counting UTF-8 bytes
            # would merge distinct Cyrillic access keys.
            if ( forbidden_control($label) || !valid_utf8($label) || !utf8::decode($label) )
            {
                fail("invalid Windows menu mnemonic for $command in $catalog->{name}");
                next;
            }
            my ($mnemonic) = $label =~ / \A [^&\r\n\t]* & (\p{L}) [^&\r\n\t]* \z /x;
            if ( !defined $mnemonic )
            {
                fail("invalid Windows menu mnemonic for $command in $catalog->{name}");
                next;
            }
            my $letter = lc $mnemonic;
            fail("duplicate Windows menu mnemonic for $command in $catalog->{name}")
              if $used{ $catalog->{name} }{$letter}++;
            my @pairs = $label =~ / [\x{10000}-\x{10FFFF}] /gx;
            fail("Windows menu label too long for $command in $catalog->{name}")
              if length($label) + @pairs >= 128;
        }
    }
    return;
}

# Only fixed TUI tables and label helpers supply translation keys.
sub harvest_tui_labels {
    my ( $text, $literal_run, $keys ) = @_;

    # These arrays and descriptions are trusted source prose.
    # Drawing helpers must never harvest or translate runtime/user
    # strings.
    while ( $text =~ / \bTAB_(?:SHORT_)?NAMES\s*=\s*\{(.*?)\}; /sgx ) {
        my $table = $1;
        while ( $table =~ /$literal_run/gx ) {
            add_literal_run( $keys, $1 );
        }
    }
    if ( my ($help) =
        $text =~ / void\ App::DrawHelp\b.*?lines\[\]\s*=\s*\{(.*?)\}; /sx )
    {
        while ( $help =~ /$literal_run/gx ) {
            my $run   = $1;
            my @parts = $run =~ / "((?:[^"\\]|\\.)*)" /gx;
            my $key   = unescape( join '', @parts );
            $key =~ s/ ^\ + //x;
            $keys->{$key} = 1 if length($key) && $key ne 'b / %';
        }
    }

    # The status/torrent renderers translate entries from these
    # fixed label tables through tr(table[index]).
    my $array_type = qr/ \b std::array \s* (?: <[^>;]*> )? \s* /x;
    my $label_name = qr/ \b (?: labels | titles | tabNames | reasons ) /x;
    while (
        $text =~ / $array_type $label_name \s* (?: = \s* )? \{ (.*?) \} ; /sgx )
    {
        my $table = $1;
        while ( $table =~ /$literal_run/gx ) {
            add_literal_run( $keys, $1 );
        }
    }
    while ( $text =~ /\boption\s*\(\s*"(?:[^"\\]|\\.)*"\s*,\s*$literal_run/gx )
    {
        add_literal_run( $keys, $1 );
    }
    while ( $text =~ /\b(?:show|add)\s*\(\s*$literal_run/gx ) {
        add_literal_run( $keys, $1 );
    }
    while ( $text =~ /\balert\s*\(\s*$literal_run/gx ) {
        add_literal_run( $keys, $1 );
    }
    while ( $text =~ /\bhint\s*\(\s*ui::Action::\w+\s*,\s*$literal_run/gx ) {
        add_literal_run( $keys, $1 );
    }
    return;
}

# Every translatable source literal must exist in all three catalogs,
# and every source plural key must exist in their plural tables.
sub harvest {
    my ($path) = @_;
    my $text = read_file($path);
    my %keys;
    my %plurals;

    # Match repository identities, not native filesystem separators.
    # Keep the original path for reads and diagnostics on Windows.
    my $source = join '/',
      File::Spec->splitdir( File::Spec->abs2rel( $path, $root ) );

    # Adjacent string literals are concatenated by the C++ compiler
    # before the lookup, so the catalog key is the whole argument, not
    # its first fragment.
    my $literal_run = qr/ ((?:"(?:[^"\\]|\\.)*"\s*)+) /x;
    check_tray_menu( $text, $literal_run ) if $source eq 'Win32/Win32App.cpp';
    if ( $source eq 'tui/Commands.h' ) {
        # Both bindings and the palette display the description. Keep the
        # long command name and the colon alias out of the catalogs.
        while ( $text =~ /
            \{ \s* Action::\w+ \s* , \s*
            $literal_run , \s* $literal_run , \s* $literal_run
        /gx ) {
            add_literal_run( \%keys, $3 );
        }
    }
    if ( $source =~ m{ \Atui/Terminal(?:Unix|Win32)\.cpp\z }x ) {
        while ( $text =~ /\bg_Error\s*=\s*$literal_run/gx ) {
            add_literal_run( \%keys, $1 );
        }
    }
    while ( $text =~ /\btr\s*\(\s*$literal_run/gx ) {
        add_literal_run( \%keys, $1 );
    }
    while ( $text =~
        /\btr\s*\(\s*\w[\w.>-]*\s*\?\s*$literal_run\s*:\s*$literal_run/gx )
    {
        my ( $true_label, $false_label ) = ( $1, $2 );
        add_literal_run( \%keys, $true_label );
        add_literal_run( \%keys, $false_label );
    }
    while ( $text =~ /\bSetStatus\s*\(\s*$literal_run/gx ) {
        add_literal_run( \%keys, $1 );
    }
    while ( $text =~ /\bBeginPrompt\s*\([^,]+,\s*$literal_run/gx ) {
        add_literal_run( \%keys, $1 );
    }
    while ( $text =~ /\bntr\s*\(\s*$literal_run\s*,\s*$literal_run/gx ) {
        my $plural = $2;
        add_literal_run( \%plurals, $plural );
    }

    # The configuration wizard passes its translatable operands through
    # ASK* macros that call tr(A/B). Harvest those literal arguments;
    # the config-key operands (C/B) are deliberately not translated.
    if ( $source eq 'tools/autoconf_i2pd.cpp' ) {
        while (
            $text =~ /\bASKYN_MACRO\s*\(\s*$literal_run\s*,\s*$literal_run/gx )
        {
            my ( $confirmation, $prompt_label ) = ( $1, $2 );
            add_literal_run( \%keys, $confirmation );
            add_literal_run( \%keys, $prompt_label );
        }
        while ( $text =~ /\bASK_(?:BOOL|TEXT)\s*\(\s*$literal_run/gx ) {
            add_literal_run( \%keys, $1 );
        }
    }

    harvest_tui_labels( $text, $literal_run, \%keys )
      if $source eq 'tui/main.cpp';
    return ( \%keys, \%plurals );
}

sub check_source_literals {
    my %used;
    my %used_plurals;
    my @all_sources = ( @sources, @optional_sources );
    for my $source (@all_sources) {
        unless ( -f $source ) {
            if ( grep { $_ eq $source } @optional_sources ) {
                my ( undef, $directory ) = File::Spec->splitpath($source);
                fail("missing source $source")
                  if length($directory) && -d $directory;
                next;
            }
            fail("missing source $source");
            next;
        }
        my ( $keys, $plurals ) = harvest($source);
        $used{$_}         = $source for keys %$keys;
        $used_plurals{$_} = $source for keys %$plurals;
    }
    for my $key ( sort keys %used ) {
        for my $catalog (@catalogs) {
            fail(
"$catalog->{name} catalog is missing source literal '$key' ($used{$key})"
            ) unless exists $catalog->{strings}{$key};
        }
    }
    for my $key ( sort keys %used_plurals ) {
        for my $catalog (@catalogs) {
            fail(
"$catalog->{name} catalog is missing plural source literal '$key' ($used_plurals{$key})"
            ) unless exists $catalog->{plurals}{$key};
        }
    }
    return;
}

check_source_literals();

if (@errors) {
    print STDERR @errors;
    exit 1;
}
my $count       = scalar keys %{ $catalogs[0]{strings} };
my $pluralCount = scalar keys %{ $catalogs[0]{plurals} };
print
"i18n catalogs: $count keys, $pluralCount plural groups, en/es/ru/zh-Hans parity OK\n";
exit 0;

=head1 NAME

check-i18n-catalogs.pl - verify the native translation catalogs

=head1 SYNOPSIS

    perl i18n/check-i18n-catalogs.pl [--root DIR]

DIR defaults to the repository containing the script.

=head1 DESCRIPTION

Compile-free contract for the Spanish, Russian and Simplified Chinese
catalogs in F<i18n/>. The English source strings are the keys, so this checker
compares each translation against the source literals rather than against a
generated message file. It fails when:

=over 4

=item *

a catalog is missing, contains a byte-order mark or CRLF, or is not valid
UTF-8;

=item *

a key appears twice, or the three catalogs do not have exactly the same key
set;

=item *

a printf conversion set differs from the English key, a leading or trailing
separator space was lost or added, a non-layout C0/DEL/C1/bidi control appears
in a key or value, or a non-empty key has an empty translation;

=item *

a protocol command word or option syntax that the UI asks the operator to type
(C<YES>, C<SHUTDOWN>, C<RESTART>, C<ON>/C<OFF>, an option such as C<--lang>),
the prompt literals C<public|private>, C<[save]>, C<history-on> and
C<history-off>, the visible product name C<OpenI2Pd>, or a technical
C<.openi2pd-*> token was changed in a translation;

=item *

a plural group has the wrong arity for its language (two forms for Spanish,
three for Russian, one for Simplified Chinese), an empty form, or a key set
that differs from the other catalogs, or an C<ntr> source plural key is
missing from a catalog;

=item *

a key is a protocol, configuration or wire identifier (for example an
C<ntcp2.*> or C<torrent.*> key, a C<TORRENT-> verb, an C<< ADMIN >> verb, an
C<I2PDTUI/> request or a magnet link), because those must never be
translated; or

=item *

a translatable literal harvested from F<tui/main.cpp>,
F<tui/TerminalUnix.cpp>, F<tui/TerminalWin32.cpp>, F<tui/Commands.h>,
F<libi2pd_client/HTTPProxy.cpp>, F<daemon/Daemon.cpp>, F<Win32/Win32App.cpp>,
F<Win32/DaemonWin32.cpp>, F<tools/autoconf_i2pd.cpp>, F<mail/main.cpp>
or F<irc/main.cpp> has no entry
in one of the catalogs. The mail and IRC clients are optional in minimal
fixtures. The configuration wizard's C<ASKYN_MACRO>, C<ASK_BOOL> and
C<ASK_TEXT> operands are harvested together with its direct C<tr> calls.

=item *

a Windows tray command lacks a translated label, exceeds its UTF-16
buffer or has a missing or duplicate keyboard mnemonic. The visible
product name C<OpenI2Pd>, technical C<.openi2pd-*> tokens and quoted
C<close> configuration values stay unchanged in every locale.

=back

=head1 FILE FORMAT

The catalogs are C++ sources holding a C<LocaleStrings> initialiser and a
plural map. Entries are read textually: adjacent string literals are
concatenated before comparison, because the compiler joins them into one key
and a translation stored against a single fragment would never match.
Backslash escapes are decoded in one left-to-right pass, so a key whose
literal text carries a backslash followed by the letter C<n> stays distinct
from a key that carries a real newline character. Harvested call sites are
C<tr(...)>, C<ntr(...)> plural keys, C<SetStatus(...)>, C<BeginPrompt(...)>,
the C<ASKYN_MACRO>/C<ASK_BOOL>/C<ASK_TEXT> wizard literals, the terminal
C<g_Error> assignment and, in F<tui/main.cpp> only, the label helpers
C<show(...)>, C<add(...)>, C<alert(...)>, C<hint(...)>, C<option(...)>, the tab-name and
label arrays and the C<DrawHelp> description lines. Runtime rows, protocol
tokens and user data remain outside harvesting. The registry contributes
the description of each action, keeping the long name and alias unchanged.

Printf operands are compared in their original argument order, including
integer width/precision operands and length modifiers. Literal C<%%> is
consumed atomically and its count is preserved separately. Native positional
directives are rejected because standard C<snprintf> does not provide the
same positional contract on every supported platform. C<%n>, unsupported
conversions and invalid length/conversion combinations fail the contract.
The same checks apply to every plural form. A literal trailing percent in
an unformatted label remains ordinary text.

=head1 OUTPUT AND EXIT STATUS

Every violation is written to STDERR and the script exits 1. A clean run
prints one summary line on STDOUT and exits 0. Invalid arguments or a missing
root print the usage line and exit 2.

=head1 DEPENDENCIES

Core Perl only (strict, warnings, Getopt::Long, File::Spec, File::Basename,
Cwd, 5.016). No compiler, catalog generator or locale installation is
required, which is why the check runs on OpenBSD base Perl.

=head1 SECURITY AND PORTABILITY

Read-only: no file is written, no program is compiled and no network is used.
Diagnostics quote catalog keys but never a credential; catalogs contain UI
text only. Control-character checks keep terminal escape and bidi sequences
out of trusted UI rows, and protected-literal checks keep typed command words
and CLI option names verbatim.
