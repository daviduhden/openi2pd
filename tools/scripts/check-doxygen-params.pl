#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check doxygen params.
#
# Compile-free guard for the parameter-documentation defects that recur
# in the source-docs lane:
#
#   1. a documented function that names some parameters with @param but
#      leaves others undocumented;
#   2. two @param entries for the same parameter inside one block;
#   3. a .c/.cpp definition that repeats the @param documentation its
#      header declaration already carries. Doxygen merges a member's
#      declaration and definition documentation, so the parameter is
#      documented twice and the run aborts.
#
# Doxygen reports these under WARN_IF_DOC_ERROR and WARN_AS_ERROR turns
# them fatal; WARN_NO_PARAMDOC is disabled, so a function with no @param
# at all is intentionally accepted.
#
# The scan is deliberately conservative: it reads the same input roots
# and file patterns as docs/Doxyfile.source, attaches a documentation
# block only when the declaration follows immediately (no preprocessor
# line, other declaration or brace in between), and reports the exact
# file, line and names. Rule 3 has to decide whether a definition and a
# declaration are the same entity; it compares the enclosing
# namespace/class chain, the unqualified function name and the parameter
# count, so an overload with a different arity or a same-named function
# in another scope is not reported. Two same-arity overloads in one
# scope cannot be told apart without a full C++ parser and stay a known
# limit.
#
# A @ref/\ref target must name a symbol collected from the tree: a
# class, struct, union, enum, namespace, typedef, using, macro or
# callable. A data member or an ordinary word is not extracted for
# every build configuration and belongs in backticks instead; Doxygen
# reports it as an unresolved reference and the lane aborts.
#
# Contract: exit 0 when every block is complete, declared once and
# every reference resolves, 1 when a defect is found, and 2 on an
# execution error. The diagnostics go to stderr; the success summary
# goes to stdout.
#

use strict;
use warnings;
use File::Find ();
use File::Spec ();

my @roots = (
    'libi2pd', 'libi2pd_client', 'privsep', 'daemon', 'tui', 'tools',
    'android/app/src/main/cpp'
);
my @extensions = ( '.h', '.hpp', '.c', '.cpp' );

my $root;
for ( my $i = 0 ; $i < @ARGV ; $i++ ) {
    if ( $ARGV[$i] eq '--root' ) {
        die "check-doxygen-params: --root needs a path\n" if $i + 1 >= @ARGV;
        $root = $ARGV[ ++$i ];
    }
    elsif ( $ARGV[$i] eq '--help' ) {
        print "usage: check-doxygen-params.pl [--root DIR]\n";
        exit 0;
    }
    else {
        print STDERR "check-doxygen-params: unknown argument '$ARGV[$i]'\n";
        exit 2;
    }
}
$root //= $ENV{PROJECT_ROOT} // File::Spec->curdir();
$root = File::Spec->rel2abs($root);
if ( !-d $root ) {
    print STDERR "check-doxygen-params: not a directory: $root\n";
    exit 2;
}

my @files;

sub collect_files {
    for my $subdir (@roots) {
        my $start = File::Spec->catdir( $root, split m{ / }x, $subdir );
        next unless -d $start;
        File::Find::find(
            {
                no_chdir => 1,
                wanted   => sub {
                    return unless -f $_;
                    return if $_ =~ m{ [\\/]tools[\\/]tests[\\/] }x;
                    my $file = $_;
                    return unless grep { $file =~ /\Q$_\E$/x } @extensions;
                    push @files, $file;
                },
            },
            $start
        );
    }
    @files = sort @files;
    return;
}

collect_files();

my $param_re = qr/ \@param\s*(?:\[[^\]]*\])?\s*([A-Za-z_]\w*) /x;
my $failures = 0;

sub mask_literals {
    my ($text) = @_;
    my $out    = '';
    my $i      = 0;
    my $len    = length $text;
    while ( $i < $len ) {
        my $ch = substr( $text, $i, 1 );
        if ( $ch eq '"' || $ch eq "'" ) {
            my $quote = $ch;
            $out .= ' ';
            $i++;
            while ( $i < $len ) {
                my $c = substr( $text, $i, 1 );
                if ( $c eq '\\' ) {
                    $out .= ' ' if $i + 1 < $len;
                    $out .= ' ' if $i < $len;
                    $i += 2;
                    next;
                }
                $out .= ' ';
                $i++;
                last if $c eq $quote;
            }
            next;
        }
        if ( $ch eq '/' && substr( $text, $i, 2 ) eq '//' ) {
            my $end = index( $text, "\n", $i );
            $end = $len if $end < 0;
            $out .= ' ' x ( $end - $i );
            $i = $end;
            next;
        }
        $out .= $ch;
        $i++;
    }
    return $out;
}

sub split_params {
    my ($text) = @_;
    my @parts;
    my $depth   = 0;
    my $current = '';
    for my $ch ( split //, $text ) {
        $depth++ if $ch =~ / [\(\[\{<] /x;
        $depth-- if $ch =~ / [\)\]\}>] /x;
        if ( $ch eq ',' && $depth == 0 ) {
            push @parts, $current;
            $current = '';
            next;
        }
        $current .= $ch;
    }
    push @parts, $current if $current =~ / \S /x;
    return @parts;
}

sub param_name {
    my ($param) = @_;
    $param =~ s/ ^\s+|\s+$ //gx;
    return if $param eq '' || $param eq 'void' || $param eq '...';

    my $depth = 0;
    my $cut   = -1;
    for my $i ( 0 .. length($param) - 1 ) {
        my $ch = substr( $param, $i, 1 );
        $depth++ if $ch =~ / [\(\[\{<] /x;
        $depth-- if $ch =~ / [\)\]\}>] /x;
        if ( $ch eq '=' && $depth == 0 ) { $cut = $i; last; }
    }
    $param = substr( $param, 0, $cut ) if $cut >= 0;
    $param =~ s/ ^\s+|\s+$ //gx;

    # Array parameters are declared as `char * argv[]`; the brackets are
    # part of the type, not part of the name.
    $param =~ s/ \[\s*\]\s*$ //x;

    if ( $param =~ / \(\s*\*\s*([A-Za-z_]\w*)\s*\) /x ) { return $1; }

    # Abstract declarators have no documentation name. A lone typedef or
    # qualified type is not an identifier declaration, even when cv or
    # elaborated-type specifiers precede it. Keep this lexical: resolving
    # arbitrary C++ types would require the compiler's symbol table.
    my $type_only = $param;
    $type_only =~ s/ \b(?:const|volatile|typename)\b / /gx;
    $type_only =~ s/ ^\s*(?:struct|class|union|enum(?:\s+class)?)\s+ //x;
    $type_only =~ s/ ^\s+|\s+$ //gx;
    return
      if $type_only =~ / \A(?:::)?[A-Za-z_]\w*(?:\s*::\s*[A-Za-z_]\w*)*\z /x;
    my $primitive_types = join '|',
      qw(signed unsigned short long int char double float bool wchar_t char8_t
      char16_t char32_t void);
    my $primitive = qr{ (?: $primitive_types ) }x;
    return if $type_only =~ / \A $primitive (?:\s+$primitive)* \z /x;
    return unless $param =~ / ([A-Za-z_]\w*)\s*$ /x;
    my $name           = $1;
    my $type_specifier = qr{ const | volatile | unsigned | signed
        | struct | class | enum | typename }x;
    return if $name =~ / ^ $type_specifier $ /x;
    return $name;
}

# Describe the declaration that follows the block: the documented
# parameter names, the parameter count (unnamed parameters included,
# because they are still part of the signature) and the possibly
# qualified function name.
sub declaration_info {
    my ( $masked, $position ) = @_;
    my $tail = substr( $masked, $position, 800 );
    $tail =~ s/ ^\s+ //x;
    my $open = index( $tail, '(' );
    return if $open < 0;
    my $prefix = substr( $tail, 0, $open );
    return if $prefix =~ / [#;\{\}] /x;
    return if ( $prefix =~ tr/\n// ) > 8;

    my $depth         = 0;
    my $closing_paren = -1;
    for my $i ( $open .. length($tail) - 1 ) {
        my $ch = substr( $tail, $i, 1 );
        $depth++ if $ch eq '(';
        if ( $ch eq ')' ) {
            $depth--;
            if ( $depth == 0 ) { $closing_paren = $i; last; }
        }
    }
    return if $closing_paren < 0;

    my $name_part  = $prefix;
    my $specifiers = join '|',
      qw(inline static constexpr consteval virtual explicit friend extern
      JNIEXPORT JNICALL __cdecl CALLBACK noexcept const override final);
    $name_part =~ s/ \b(?: template\s*<[^;{}]*?> | $specifiers )\b / /gx;
    $name_part =~ s/ ^\s+|\s+$ //gx;
    return if $name_part eq '';
    my $qualified_name = qr{ [A-Za-z_]\w*(?:::[A-Za-z_]\w*)* }x;
    return
      unless $name_part =~
      / ( $qualified_name | operator\s*[^\s(]+ | ~[A-Za-z_]\w* )\s*$ /x;
    my $full       = $1;
    my @words      = split / \s+ /x, $name_part;
    my $last_word  = $words[-1] // '';
    my $statement  = qr{ if | for | while | switch | catch | return }x;
    my $type_query = qr{ sizeof | decltype | static_assert | alignof }x;
    return if $last_word =~ / ^(?: $statement | $type_query )$ /x;

    my @names;
    my $arity = 0;
    for my $part (
        split_params( substr( $tail, $open + 1, $closing_paren - $open - 1 ) ) )
    {
        ( my $plain = $part ) =~ s/ ^\s+|\s+$ //gx;
        next if $plain eq '' || $plain eq 'void' || $plain eq '...';
        $arity++;
        my $name = param_name($part);
        push @names, $name if defined $name;
    }

    my ( $qualifier, $simple ) = ( '', $full );
    if ( $full =~ / ^(.*)::([A-Za-z_]\w*)$ /x ) {
        $qualifier = $1;
        $simple    = $2;
    }
    return {
        names     => \@names,
        arity     => $arity,
        name      => $simple,
        qualifier => $qualifier
    };
}

# Classify one opening brace by the statement text that precedes it. A
# namespace, class, struct or union contributes its name to the scope
# chain; every other brace is a marker, so a declaration inside a
# function body cannot be mistaken for a namespace-level declaration.
sub scope_marker {
    my ($tail) = @_;
    $tail                    =~ s/ ^\s+|\s+$ //gx;
    $tail                    =~ s/ ^template\s*<[^;{}]*?>\s* //x;
    return '{}' unless $tail =~ / ^(namespace|class|struct|union)\b(.*)$ /sx;
    my $kind = $1;
    my $rest = $2;
    if ( $kind eq 'namespace' ) {
        return $1 if $rest =~ / ^\s*([A-Za-z_]\w*) /x;
        return '{}';
    }
    $rest =~ s/ :.*$ //sx;    # drop the base clause before the opening brace
    my @words = grep { / ^[A-Za-z_]\w*$ /x } split / \s+ /x, $rest;
    @words = grep { !/ ^(?:final|alignas)$ /x } @words;
    @words = grep { !/ ^[A-Z][A-Z0-9_]*$ /x } @words;     # export macro
    return $words[-1] if @words;
    return '{}';
}

sub scope_at {
    my ( $masked, $position ) = @_;
    my @stack;
    my $tail      = '';
    my $directive = 0;
    my $length    = length $masked;
    my $limit     = $position < $length ? $position : $length;
    for ( my $i = 0 ; $i < $limit ; ++$i ) {
        my $ch = substr( $masked, $i, 1 );
        if ( $ch eq '{' ) {
            push @stack, scope_marker($tail);
            $tail = '';
            next;
        }
        if ( $ch eq '}' ) { pop @stack; $tail = ''; next; }
        if ( $ch eq ';' ) { $tail = ''; next; }
        if ( $ch eq '#' ) { $directive = 1; }
        if ( $ch eq "\n" ) {

            # A preprocessor line is not part of a declaration head, so it
            # must not stop the next scope keyword from being recognised.
            $tail      = '' if $directive;
            $directive = 0;
            next;
        }
        $tail .= $ch;
        $tail = substr( $tail, -400 ) if length($tail) > 400;
    }
    return \@stack;
}

# Identity of the documented entity. The enclosing scope plus the
# qualifier written on the name covers "void Class::name (...)" in a
# .cpp against the in-class declaration in the header.
sub entity_key {
    my ( $masked, $start, $info ) = @_;
    my @scope     = @{ scope_at( $masked, $start ) };
    my $prefix    = join( '::', @scope );
    my $qualifier = $info->{qualifier};
    my $leading   = $prefix . '::';
    if ( $prefix ne '' && index( $qualifier, $leading ) == 0 ) {
        $qualifier = substr( $qualifier, length($leading) );
    }
    push @scope, $qualifier if $qualifier ne '';
    return
      join( '::', @scope ) . "\x00" . $info->{name} . "\x00" . $info->{arity};
}

sub display_path {
    my ($path) = @_;
    my $display = File::Spec->abs2rel( $path, $root );
    $display =~ s{ \\ }{/}gx;
    return $display;
}

sub doc_blocks {
    my ($source) = @_;
    my @blocks;
    while ( $source =~ m{ /\*\*(.*?)\*/ }gsx ) {
        push @blocks, { start => $-[0], end => $+[0], text => $1 };
    }
    while ( $source =~ m{ ((?:^[ \t]*///[^\n]*\n)+) }gmx ) {
        push @blocks, { start => $-[0], end => $+[0], text => $1 };
    }
    return @blocks;
}

sub block_line {
    my ( $source, $start ) = @_;
    return 1 + ( substr( $source, 0, $start ) =~ tr/\n// );
}

sub read_source {
    my ($path) = @_;
    open my $fh, '<:raw', $path
      or do {
        print STDERR "check-doxygen-params: cannot read $path: $!\n";
        exit 2;
      };
    local $/ = undef;
    my $source = <$fh>;
    close $fh;
    return defined $source ? $source : '';
}

my @documents;
for my $path (@files) {
    my $source = read_source($path);
    my $masked = $source;
    $masked =~ s{ /\*.*?\*/ }{ ' ' x length ($&) }gsex;
    $masked = mask_literals($masked);
    push @documents,
      {
        path      => $path,
        source    => $source,
        masked    => $masked,
        is_header => ( $path =~ / \.(?:h|hpp)$ /x ? 1 : 0 )
      };
}

# Symbols a documentation reference may resolve to. Data members are
# deliberately absent: Doxygen extracts them only when they carry their
# own documentation, so a generic member name is not a stable target.
my %referenced_symbols;
for my $document (@documents) {
    my $masked = $document->{masked};
    my $declarator =
      qr{ class | struct | union | namespace | typedef | using }x;
    while ( $masked =~ / \b$declarator\s+([A-Za-z_]\w*) /gx ) {
        $referenced_symbols{$1} = 1;
    }
    while ( $masked =~ / \benum(?:\s+class)?\s+([A-Za-z_]\w*) /gx ) {
        $referenced_symbols{$1} = 1;
    }
    while ( $masked =~ / \b([A-Za-z_]\w*)\s*\( /gx ) {
        $referenced_symbols{$1} = 1;
    }
    while ( $masked =~ / ^\s*\#\s*define\s+([A-Za-z_]\w*) /mgx ) {
        $referenced_symbols{$1} = 1;
    }
}

# Pass 1: every header declaration that documents parameters. Rule 3
# keeps a definition from repeating that contract; the first declaration
# owns it.
my %header_contract;

sub collect_header_contracts {
    for my $document ( grep { $_->{is_header} } @documents ) {
        for my $block ( doc_blocks( $document->{source} ) ) {
            my %documented;
            while ( $block->{text} =~ /$param_re/gx ) { $documented{$1} = 1; }
            next unless %documented;
            my $info = declaration_info( $document->{masked}, $block->{end} );
            next unless $info;
            my $key = entity_key( $document->{masked}, $block->{start}, $info );
            next if exists $header_contract{$key};
            $header_contract{$key} = {
                path => display_path( $document->{path} ),
                line => block_line( $document->{source}, $block->{start} )
            };
        }
    }
    return;
}

collect_header_contracts();

# Pass 2: the per-block rules and the declaration/definition duplicate.
sub check_parameter_documentation {
    for my $document (@documents) {
        my $source = $document->{source};
        my $masked = $document->{masked};
        for my $block ( doc_blocks($source) ) {
            my %documented;
            while ( $block->{text} =~ /$param_re/gx ) { $documented{$1} = 1; }
            next unless %documented;    # WARN_NO_PARAMDOC is disabled.

            my $line    = block_line( $source, $block->{start} );
            my $display = display_path( $document->{path} );

            my %seen;
            my @repeated;
            while ( $block->{text} =~ /$param_re/gx ) {
                push @repeated, $1 if $seen{$1}++;
            }
            if (@repeated) {
                print STDERR "$display:$line: duplicate \@param '$_' in one "
                  . "documentation block\n"
                  for @repeated;
                $failures++;
            }

            my $info = declaration_info( $masked, $block->{end} );
            next unless $info;

            my %declared   = map  { $_ => 1 } @{ $info->{names} };
            my @undeclared = grep { !$declared{$_} } sort keys %documented;
            if (@undeclared) {
                print STDERR
                  "$display:$line: documented parameter(s) not in the ",
                  "declaration: ", join( ', ', @undeclared ), "\n";
                $failures++;
            }

            my @missing = grep { !$documented{$_} } @{ $info->{names} };
            if (@missing) {
                print STDERR "$display:$line: undocumented parameter(s): ",
                  join( ', ', @missing ), "\n";
                $failures++;
            }

            next if $document->{is_header};
            my $key         = entity_key( $masked, $block->{start}, $info );
            my $declaration = $header_contract{$key} or next;
            print STDERR "$display:$line: duplicate \@param documentation for ",
              "$info->{name}; the declaration in $declaration->{path}:",
              "$declaration->{line} already documents it\n";
            $failures++;
        }
    }
    return;
}

check_parameter_documentation();

# Pass 3: a cross-reference must name an extractable symbol. Doxygen
# reports an unknown target as a doc error and WARN_AS_ERROR makes it
# fatal; a generic member name such as `mutex` is exactly the case this
# rejects, while types, namespaces, macros and callables resolve.
sub check_document_references {
    for my $document (@documents) {
        my $source = $document->{source};
        for my $block ( doc_blocks($source) ) {
            while ( $block->{text} =~
                / (?:\@ref|\\ref)\s+\#?([A-Za-z_]\w*(?:::[A-Za-z_]\w*)*) /gx )
            {
                my $target = $1;
                my $simple = $target;
                $simple = $1 if $target =~ / ::([A-Za-z_]\w*)$ /x;
                next if $referenced_symbols{$simple};
                my $line = block_line( $source, $block->{start} );
                print STDERR display_path( $document->{path} )
                  . ":$line: unresolved "
                  . "\@ref target '$target'; use backticks for a word or a data "
                  . "member\n";
                $failures++;
            }
        }
    }
    return;
}

check_document_references();

# Pass 4: Doxygen command blocks must balance, and Javadoc-only inline
# tags are not Doxygen syntax. `{@code x}` in a C/C++ comment looks like
# an opening `@code` block with no `@endcode`, so Doxygen aborts at the
# end of the comment; use backticks instead. The same balance rule covers
# a forgotten @endverbatim.
for my $document (@documents) {
    my $source = $document->{source};
    for my $block ( doc_blocks($source) ) {
        my $text    = $block->{text};
        my $line    = block_line( $source, $block->{start} );
        my $display = display_path( $document->{path} );
        if ( $text =~ / \{\@(?:code|link|literal|inheritDoc)\b /x ) {
            print STDERR "$display:$line: Javadoc inline tag in a C/C++ "
              . "comment; use backticks\n";
            $failures++;
        }
        my $balanced = $text;
        $balanced =~ s/ \{\@(?:code|link|literal|inheritDoc)\b[^}]*\} //gx;
        for my $kind (qw(code verbatim)) {
            my $opened = () = $balanced =~ /(?:\@${kind}|\\${kind})\b/gx;
            my $closed = () = $balanced =~ /(?:\@end${kind}|\\end${kind})\b/gx;
            next if $opened == $closed;
            print STDERR "$display:$line: unbalanced \@$kind/\@end$kind\n";
            $failures++;
        }
    }
}

if ($failures) {
    print STDERR "check-doxygen-params: $failures documentation defect(s)\n";
    exit 1;
}
print "check-doxygen-params: parameter documentation is complete, declared "
  . "once and every reference resolves\n";
exit 0;

=head1 NAME

check-doxygen-params.pl - static Doxygen comment contract checker

=head1 SYNOPSIS

    perl tools/scripts/check-doxygen-params.pl [--root DIR]

DIR defaults to C<$ENV{PROJECT_ROOT}> or the current directory and must
contain the source roots named in the header comment.

=head1 DESCRIPTION

Reads C/C++ headers and sources under the same roots as
F<docs/Doxyfile.source> (skipping F<tools/tests>), masks string and
character literals, and checks documentation blocks for partial
C<@param> lists, duplicate C<@param> entries and definition/header
C<@param> duplication. It also verifies balanced C<@code>/C<@endcode>
and C<@verbatim>/C<@endverbatim> blocks, rejects Javadoc inline tags in
C/C++ comments and requires every C<@ref> target to name a symbol
collected from the scanned tree.

=head1 OUTPUT AND EXIT STATUS

Diagnostics go to STDERR with file, line and affected names; a clean run
prints a one-line summary on STDOUT. Exit status is 0 when every checked
block is clean, 1 when documentation defects are found, and 2 for
unknown arguments or unreadable roots/source files; a missing C<--root>
operand terminates through C<die>.

=head1 LIMITS

The parser is lexical rather than a full C++ parser: a documentation
block counts only when it immediately precedes a declaration, and two
same-arity overloads in one scope cannot be distinguished when matching
a definition to its declaration.

=head1 DEPENDENCIES

Core Perl only (strict, warnings, File::Find, File::Spec, 5.016); no
CPAN module is required.

=head1 SECURITY AND PORTABILITY

Read-only and offline. It never invokes Doxygen, a compiler or a shell,
and never prints matched source text. Path handling uses core
File::Spec/File::Find operations so the same scan works on POSIX and
Windows checkouts.
