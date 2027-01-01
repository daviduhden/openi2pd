#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: native i18n catalog checker fixtures.
#
# Negative fixtures for source harvesting, plural-key coverage, separator
# parity, protected typed literals, terminal controls and catalog
# encoding. Every fixture lives in a File::Temp tree; the real
# repository is never modified and no compiler or project binary is run.

use strict;
use warnings;
use 5.016;
use Carp qw(croak);

use Errno      qw(EINTR);
use File::Path qw(make_path);
use File::Spec;
use File::Temp qw(tempdir);
use FindBin    qw($Bin);
use IPC::Open3 qw(open3);
use Test::More;

my $root = File::Spec->rel2abs( File::Spec->catdir( $Bin, File::Spec->updir ) );
my $checker = File::Spec->catfile( $root, 'i18n', 'check-i18n-catalogs.pl' );

my @catalogs = qw(Spanish.cpp Russian.cpp ChineseSimplified.cpp);
my @sources  = (
    'tui/main.cpp',         'libi2pd_client/HTTPProxy.cpp',
    'daemon/Daemon.cpp',    'tools/autoconf_i2pd.cpp',
    'tui/TerminalUnix.cpp', 'tui/TerminalWin32.cpp',
    'mail/main.cpp',        'tui/Commands.h',
    'irc/main.cpp',         'Win32/Win32App.cpp',
    'Win32/DaemonWin32.cpp'
);

sub write_file {
    my ( $path, $contents ) = @_;
    my ( undef, $dir )      = File::Spec->splitpath($path);
    make_path($dir) unless -d $dir;
    open my $fh, '>:raw', $path or die "open $path: $!\n";
    print {$fh} $contents;
    close $fh or die "close $path: $!\n";
    return;
}

sub cpp_string {
    my ($value) = @_;
    $value =~ s/\\/\\\\/gx;
    $value =~ s/"/\\"/gx;
    $value =~ s/\n/\\n/gx;
    $value =~ s/\r/\\r/gx;
    $value =~ s/\t/\\t/gx;
    return '"' . $value . '"';
}

sub catalog_text {
    my ( $entries, $plurals ) = @_;
    my $text = "static const LocaleStrings strings {\n";
    for my $entry (@$entries) {
        my ( $key, $value ) = @$entry;
        $text .=
          '    { ' . cpp_string($key) . ', ' . cpp_string($value) . " },\n";
    }
    $text .= "};\n";
    $text .=
"static const std::map<std::string, std::vector<std::string>> plurals {\n";
    for my $plural ( @{ $plurals || [] } ) {
        my ( $key, @forms ) = @$plural;
        $text .=
            '    { '
          . cpp_string($key) . ', { '
          . join( ', ', map { cpp_string($_) } @forms )
          . " } },\n";
    }
    $text .= "};\n";
    return $text;
}

sub make_fixture {
    my ( $tmp, $entries, $plurals, $sources, $raw_catalogs ) = @_;
    my $catalog_body = catalog_text( $entries, $plurals );
    for my $name (@catalogs) {
        my $body =
            $raw_catalogs && exists $raw_catalogs->{$name}
          ? $raw_catalogs->{$name}
          : $catalog_body;
        write_file( File::Spec->catfile( $tmp, 'i18n', $name ), $body );
    }
    for my $source (@sources) {
        my $body =
            $sources && exists $sources->{$source}
          ? $sources->{$source}
          : "// no translatable literal\n";
        write_file( File::Spec->catfile( $tmp, split m{/}x, $source ), $body );
    }
    return;
}

sub run_checker {
    my ($tmp) = @_;
    my $pid =
      open3( my $input, my $output, undef, $^X, $checker, '--root', $tmp );
    close $input or die "close checker input: $!\n";
    binmode $output, ':raw' or die "set checker output mode: $!\n";
    local $/ = undef;
    my $captured = <$output> // '';
    close $output or die "close checker output: $!\n";
    my $waited;
    do { $waited = waitpid( $pid, 0 ); } while $waited < 0 && $! == EINTR;
    croak 'cannot reap checker' unless $waited == $pid;
    my $status = $?;
    return ( 255,          $captured ) if $status < 0 || ( $status & 127 );
    return ( $status >> 8, $captured );
}

sub fixture_result {
    my ( $entries, $plurals, $sources, $raw_catalogs ) = @_;
    my $tmp = tempdir( CLEANUP => 1 );
    make_fixture( $tmp, $entries, $plurals, $sources, $raw_catalogs );
    return run_checker($tmp);
}

# A literal catalog key can include spaces and regex metacharacters.
sub missing_literal {
    my ($diagnostic) = @_;
    return qr/\Q$diagnostic\E/x;
}

my @base = ( [ 'Status', 'Estado' ] );

my ( $code, $out ) = fixture_result( \@base, [], {}, {} );
is( $code, 0, 'clean fixture passes the native catalog contract' );
like( $out, qr/1[ ]keys/x, 'clean fixture reports coverage' );

( $code, $out ) = fixture_result(
    \@base, [],
    {
        'tui/Commands.h' =>
          '{ Action::Files, "torrent-files", "torrent files", "Show " "files", Scope::Transfer },',
        'tui/main.cpp' => 'hint (ui::Action::Files, "File hint");'
    },
    {}
);
is( $code, 1, 'registry descriptions and keyboard hints require translations' );
like( $out, missing_literal("missing source literal 'Show files'"),
    'concatenated display text is harvested' );
like( $out, missing_literal("missing source literal 'File hint'"),
    'status bar labels are harvested' );
unlike( $out, qr/torrent[- ]files/x, 'command ID and alias stay literal' );

( $code, $out ) = fixture_result( \@base, [],
    { 'Win32/Win32App.cpp' => 'CopyWindowText (nid.szInfo, tr ("Check the local log."));' }, {} );
is( $code, 1, 'Windows router error notification requires translation' );
like( $out, missing_literal("missing source literal 'Check the local log.'"),
    'fixed Windows router error is harvested' );

my $tray = {
    'Win32/Win32App.cpp' => 'item (ID_APP, tr ("Show " "&status"));'
      . "\n" . 'item (ID_EXIT, tr ("E&xit now"));'
};
my @tray_labels = (
    [ 'Show &status', 'Показать &состояние' ],
    [ 'E&xit now',    '&Выйти' ]
);
( $code, $out ) = fixture_result( \@tray_labels, [], $tray, {} );
is( $code, 0, 'Windows menu mnemonics use whole Unicode letters' );

( $code, $out ) = fixture_result( \@base, [], $tray, {} );
is( $code, 1, 'Windows tray labels require catalog entries' );
like( $out, missing_literal("missing source literal 'Show &status'"),
    'Windows menu entries preserve the full adjacent key' );

for my $case (
    [ '&Сразу выйти', 'duplicate Windows menu mnemonic' ],
    [ 'Выйти',        'invalid Windows menu mnemonic' ],
    [ 'В&&ыйти',      'invalid Windows menu mnemonic' ],
    [ "E&xit\xD8\x9C", 'invalid Windows menu mnemonic' ],
    [ "E&xit\xE2\x80\xA8", 'invalid Windows menu mnemonic' ],
    [ "E&xit\xE2\x80\xA9", 'invalid Windows menu mnemonic' ],
    [ '&X' . ( "\xF0\x9F\x8C\x90" x 63 ), 'Windows menu label too long' ]
  )
{
    my ( $label, $issue ) = @$case;
    ( $code, $out ) = fixture_result(
        [ $tray_labels[0], [ 'E&xit now', $label ] ],
        [], $tray, {}
    );
    is( $code, 1, "Windows tray rejects $issue" );
    like( $out, missing_literal("$issue for ID_EXIT"),
        'the affected command is identified' );
}

( $code, $out ) = fixture_result( \@base, [],
    { 'Win32/Win32App.cpp' => 'item (ID_APP, "Show &status");' }, {} );
is( $code, 1, 'a direct English menu label bypasses translation' );
like( $out, missing_literal('untranslated Windows menu command ID_APP'),
    'literal bypass names the affected menu item' );

( $code, $out ) = fixture_result(
    \@base,
    [],
    {
        'tools/autoconf_i2pd.cpp' =>
          'ASKYN_MACRO ("Ask probe", "Enter probe", "probe", Regexps::path);'
          . "\n"
          . 'ASK_BOOL ("Bool probe", "bool");' . "\n"
    },
    {},
);
is( $code, 1, 'autoconf ASK* macro literals require catalog entries' );
like(
    $out,
    missing_literal("missing source literal 'Ask probe'"),
    'ASKYN_MACRO confirmation operand is harvested'
);
unlike(
    $out,
    missing_literal("missing source literal 'Askprobe'"),
    'a missing space changes the catalog key'
);
like(
    $out,
    missing_literal("missing source literal 'Enter probe'"),
    'ASKYN_MACRO prompt operand is harvested'
);
like(
    $out,
    missing_literal("missing source literal 'Bool probe'"),
    'ASK_BOOL operand is harvested'
);

( $code, $out ) = fixture_result( \@base, [],
    { 'mail/main.cpp' => 'Screen (tr ("Mail probe"));' . "\n" }, {}, );
is( $code, 1, 'optional mail client literals require catalog entries' );
like(
    $out,
    missing_literal("missing source literal 'Mail probe'"),
    'mail/main.cpp is harvested when present'
);

( $code, $out ) = fixture_result( \@base, [],
    { 'irc/main.cpp' => 'return tr ("IRC probe");' . "\n" }, {}, );
is( $code, 1, 'optional IRC client literals require catalog entries' );
like(
    $out,
    missing_literal("missing source literal 'IRC probe'"),
    'irc/main.cpp is harvested when present'
);

( $code, $out ) = fixture_result(
    \@base,
    [],
    {
        'tui/main.cpp' =>
'static constexpr std::array<std::string_view, 1> tabNames = { "Files " "probe" };'
          . "\n"
    },
    {},
);
is( $code, 1, 'fixed TUI label tables require catalog entries' );
like(
    $out,
    missing_literal("missing source literal 'Files probe'"),
    'tabNames label table is harvested'
);

( $code, $out ) = fixture_result(
    \@base,
    [],
    {
        'tui/main.cpp' =>
'void probe (bool flag) { auto value = tr (flag ? "Probe yes" : "Probe no"); }'
          . "\n"
    },
    {},
);
is( $code, 1, 'ternary tr() labels require catalog entries' );
like(
    $out,
    missing_literal("missing source literal 'Probe yes'"),
    'ternary true label is harvested'
);
like(
    $out,
    missing_literal("missing source literal 'Probe no'"),
    'ternary false label is harvested'
);

( $code, $out ) = fixture_result(
    \@base,
    [],
    {
        'tui/main.cpp' =>
          'void probe (int n) { auto value = ntr ("one item", "%d items", n); }'
          . "\n"
    },
    {},
);
is( $code, 1, 'ntr plural keys must exist in every catalog' );
like(
    $out,
    missing_literal("missing plural source literal '%d items'"),
    'plural lookup is keyed by the English plural operand'
);

( $code, $out ) = fixture_result( [ [ ' | label ', '|label' ] ], [], {}, {}, );
is( $code, 1, 'separator spaces are compared on both sides' );
like(
    $out,
    qr/leading[ ]space[ ]mismatch/x,
    'lost leading composition space is reported'
);
like(
    $out,
    qr/trailing[ ]space[ ]mismatch/x,
    'lost trailing composition space is reported'
);

( $code, $out ) = fixture_result( [ [ 'label', 'label ' ] ], [], {}, {} );
is( $code, 1, 'an added trailing composition space is rejected' );
like(
    $out,
    qr/trailing[ ]space[ ]mismatch/x,
    'added trailing composition space is reported'
);

( $code, $out ) = fixture_result(
    [
        [ 'Start OpenI2Pd',              'Iniciar OpenI2Pd' ],
        [ 'Scan .openi2pd-state/inbox?', '¿Revisar .openi2pd-state/inbox?' ],
    ],
    [],
    {},
    {},
);
is( $code, 0, 'OpenI2Pd display and technical .openi2pd-* token coexist' );

( $code, $out ) = fixture_result(
    [
        [ '--lang requires a language', '--language requiere un idioma' ],
        [ 'Type YES to confirm',        'Escriba Sí para confirmar' ],
        [ 'Start OpenI2Pd',             'Iniciar OpenI2Pd2' ],
        [ 'Scan .openi2pd-state/inbox?', 'Revisar .openi2pd2-state/inbox?' ],
        [ q{Use 'minimize'},            q{Usa 'minimizar'} ],
        [
'[save] down up slots | start 0-1440/pause/history-on/history-off: ',
'[guardar] down up slots | start 0-1440/pausa/history-on/history-off: '
        ],
    ],
    [],
    {},
    {},
);
is( $code, 1, 'typed command and option literals stay verbatim' );
like(
    $out,
    qr/protected[ ]literal[ ]'--lang'[ ]changed/x,
    'CLI flag spelling is protected'
);
like(
    $out,
    qr/protected[ ]literal[ ]'YES'[ ]changed/x,
    'confirmation command word is protected'
);
like( $out, missing_literal("protected literal 'OpenI2Pd' changed"),
    'the product display name cannot acquire a suffix' );
like( $out, missing_literal("protected literal 'openi2pd' changed"),
    'technical .openi2pd-* tokens stay literal' );
like( $out, missing_literal("protected literal ''minimize'' changed"),
    'the Windows configuration value stays literal' );
like(
    $out,
    qr/protected[ ]literal[ ]'\[save\]'[ ]changed/x,
    'bracketed prompt literal is protected'
);

( $code, $out ) =
  fixture_result( [ [ 'Status', "Estado\xC2\x9B" ] ], [], {}, {} );
is( $code, 1, 'terminal C1 control characters are rejected' );
like(
    $out,
    qr/control[ ]character[ ]in[ ]value/x,
    'C1 control diagnostic identifies the value'
);

( $code, $out ) =
  fixture_result( [ [ 'Status', "Estado\xE2\x80\xAE" ] ], [], {}, {} );
is( $code, 1, 'bidi override characters are rejected in trusted rows' );
like(
    $out,
    qr/control[ ]character[ ]in[ ]value/x,
    'bidi control diagnostic identifies the value'
);

( $code, $out ) = fixture_result(
    \@base, [ [ '%d files', '%d file', "%d files\xD8\x9C" ] ], {},
    {
        'Russian.cpp' =>
          catalog_text( \@base, [ [ '%d files', '%d file', '%d files', '%d files' ] ] ),
        'ChineseSimplified.cpp' => catalog_text( \@base, [ [ '%d files', '%d files' ] ] )
    }
);
is( $code, 1, 'a bidi mark in plural text is rejected' );
like( $out, missing_literal('control character in plural form in es'),
    'plural control rejection is independent of the number of forms' );

( $code, $out ) = fixture_result( [ [ 'Status', '' ] ], [], {}, {} );
is( $code, 1, 'an empty translation is rejected' );
like(
    $out,
    qr/empty[ ]translation[ ]for[ ]'Status'/x,
    'empty translation diagnostic names the key'
);

( $code, $out ) =
  fixture_result( \@base, [], {},
    { 'Spanish.cpp' => "\xEF\xBB\xBF" . catalog_text( \@base, [] ) },
  );
is( $code, 1, 'a byte-order mark anywhere in a catalog is rejected' );
like( $out, qr/BOM[ ]in[ ].*Spanish\.cpp/x,
    'BOM diagnostic names the catalog' );

( $code, $out ) = fixture_result(
    \@base,
    [],
    {},
    {
            'Russian.cpp' => "static const LocaleStrings strings {\r\n"
          . "    { \"Status\", \"Статус\" },\r\n"
          . "};\r\n"
    },
);
is( $code, 1, 'CRLF catalog line endings are rejected' );
like(
    $out,
    qr/CRLF[ ]in[ ].*Russian\.cpp/x,
    'CRLF diagnostic names the catalog'
);

( $code, $out ) = fixture_result(
    \@base,
    [],
    {},
    {
            'ChineseSimplified.cpp' => "static const LocaleStrings strings {\n"
          . "    { \"Status\", \"\xFF\" },\n" . "};\n"
    },
);
is( $code, 1, 'invalid UTF-8 catalog bytes are rejected' );
like(
    $out,
    qr/invalid[ ]UTF-8[ ]in[ ].*ChineseSimplified\.cpp/x,
    'invalid UTF-8 diagnostic names the catalog'
);

done_testing();
