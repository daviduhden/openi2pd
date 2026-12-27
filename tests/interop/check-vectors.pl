#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check vectors.
#
# Validates checked-in interoperability fixtures and provenance
# references, and can optionally run a user-supplied C++ harness per
# case; it never downloads, writes the reference tree or builds Java.
#

use strict;
use warnings;
use 5.016;
use Carp         qw(croak);
use Getopt::Long qw(GetOptions);
use Digest::SHA  qw(sha256_hex);
use JSON::PP;
use File::Find qw(find);
use File::Spec;
use File::Temp     ();
use File::Basename qw(dirname);
use Cwd            ();

# These pins describe the historical corpus provenance (I2P Java
# 2.13.0), not the current compatibility target (2.14.1, checked
# separately by check-reference.sh). Do not relabel unchecked fixtures.
my $TAG        = 'i2p-2.13.0';
my $COMMIT     = '9134f808337b401e8e53c73734c81fab04280c9d';
my $SCRIPT_DIR = dirname( File::Spec->rel2abs($0) );

my ( $reference, $binary, $vectors, $case, $list, $require_reference, $help );
$reference = $ENV{I2P_JAVA_FIXTURE_REFERENCE}
  if defined $ENV{I2P_JAVA_FIXTURE_REFERENCE};

GetOptions(
    'reference=s'       => \$reference,
    'binary=s'          => \$binary,
    'vectors=s'         => \$vectors,
    'case=s'            => \$case,
    'list'              => \$list,
    'require-reference' => \$require_reference,
    'help|h'            => \$help,
) or usage(2);

if ($help) { usage(0); }

$vectors = File::Spec->catdir( $SCRIPT_DIR, 'vectors' ) unless defined $vectors;
$vectors = File::Spec->rel2abs($vectors);

sub usage {
    my ($code) = @_;
    my $name = File::Spec->abs2rel( $0, $SCRIPT_DIR );
    print STDERR <<"USAGE";
usage: $name [options]

  --reference DIR        validate historical I2P Java 2.13.0 corpus provenance
                         (default: \$I2P_JAVA_FIXTURE_REFERENCE, if set)
  --require-reference    fail when no reference checkout is available
  --binary PATH          run a C++ vector harness: PATH --case ID DECODED_INPUT
  --vectors DIR          fixture root (default: tests/interop/vectors)
  --case ID              select one case
  --list                 list cases without reading fixtures
  --help                 this text

Without --binary the script only validates checked-in fixtures (hashes,
field sizes, I2NP checksums, I2CP length framing) and provenance line
references.  It prints "not executed" for every differential case.
With --binary it writes the decoded input bytes to a private temporary
file and passes that path as INPUT.  The current 2.14.1 target checkout
belongs to check-reference.sh instead; these fixtures have not been
re-derived or validated against that target.
USAGE
    exit $code;
}

sub find_git {
    if (   defined $ENV{GIT}
        && length $ENV{GIT}
        && File::Spec->file_name_is_absolute( $ENV{GIT} )
        && -x $ENV{GIT} )
    {
        return Cwd::abs_path( $ENV{GIT} );
    }
    for my $directory ( File::Spec->path ) {

        # Only absolute PATH entries are trusted: a relative entry
        # (including the implicit empty one) could resolve to an
        # unrelated program in the current directory.
        next
          unless length $directory
          && File::Spec->file_name_is_absolute($directory);
        my $candidate = File::Spec->catfile( $directory, 'git' );
        next unless -f $candidate && -x _;
        my $absolute = Cwd::abs_path($candidate);
        return $absolute if defined $absolute && -x $absolute;
    }
    return;
}

sub run_git {
    my (@args) = @_;
    my $git = find_git();
    return ( undef, 'git not found in an absolute PATH directory' )
      unless defined $git;

    # List-form pipe open: the argument vector is handed to the process
    # directly, so no shell interprets the reference path or the git
    # options.
    open my $fh, '-|', $git, '--no-replace-objects', '--no-optional-locks',
      '-C', $reference, @args
      or return ( undef, "git: $!" );
    local $/ = undef;
    my $out    = <$fh>;
    my $closed = close $fh;
    $out = '' unless defined $out;
    return ( undef, 'git ' . join( ' ', @args ) . ' failed' )
      unless $closed;
    return ( $out, undef );
}

sub validate_reference {
    return 0 unless defined $reference && length $reference;
    if ( !-d File::Spec->catdir( $reference, '.git' ) ) {
        print STDERR "not a git checkout: $reference\n";
        return 2;
    }
    my ( $commit, $err ) = run_git( 'rev-parse', 'HEAD' );
    if ( defined $err ) { print STDERR "$err\n"; return 2; }
    chomp $commit;
    if ( $commit ne $COMMIT ) {
        print STDERR "unexpected reference commit: $commit\n";
        return 2;
    }
    my ( $tag_commit, $terr ) =
      run_git( 'rev-parse', '--verify', "refs/tags/$TAG^{commit}" );
    if ( defined $terr ) { print STDERR "$terr\n"; return 2; }
    chomp $tag_commit;
    if ( $tag_commit ne $COMMIT ) {
        print STDERR "unexpected reference commit for tag $TAG: $tag_commit\n";
        return 2;
    }
    my ( $status, $serr ) =
      run_git( 'status', '--porcelain', '--untracked-files=all' );
    if ( defined $serr ) { print STDERR "$serr\n"; return 2; }
    if ( $status ne '' ) {
        print STDERR "reference tree is not clean\n";
        return 2;
    }
    my $writable = -w $reference ? 1 : 0;
    if ($writable) {
        print STDERR
          "warning: reference tree is writable; chmod -R a-w is recommended\n";
    }
    print "reference: $TAG $COMMIT clean read-only=", ( $writable ? 0 : 1 ),
      "\n";
    return 1;
}

sub read_input {
    my ( $path, $format ) = @_;
    open my $fh, '<', $path or die "open $path: $!\n";
    binmode $fh;
    local $/ = undef;
    my $raw = <$fh>;
    close $fh;
    $raw = '' unless defined $raw;
    return $raw if $format ne 'hex';
    $raw =~ s/ ^[ \t]*\#.*$ //mgx;
    $raw =~ s/ \s+ //gx;
    die "odd hex length in $path\n" if length($raw) % 2;
    die "non-hex character in $path\n" unless $raw =~ / \A[0-9a-fA-F]*\z /x;
    return pack 'H*', $raw;
}

sub load_cases {
    my @found;
    find(
        sub {
            return unless -f $_ && / \.case\.json\z /x;
            push @found, File::Spec->rel2abs($_);
        },
        $vectors,
    );
    my @cases;
    for my $path ( sort @found ) {
        open my $fh, '<', $path or die "open $path: $!\n";
        local $/ = undef;
        my $text = <$fh>;
        close $fh;
        my $data = eval { JSON::PP->new->decode($text) };
        croak "invalid JSON in $path: $@" unless defined $data;
        $data->{_path} = $path;
        $data->{_dir}  = dirname($path);
        push @cases, $data;
    }
    die "no .case.json files under $vectors\n" unless @cases;
    return @cases;
}

sub check_provenance {
    my ( $c, $ref ) = @_;
    my @errors;
    my $prov = $c->{provenance};
    if (   ref($prov) ne 'HASH'
        || ref( $prov->{java} ) ne 'ARRAY'
        || !@{ $prov->{java} } )
    {
        push @errors, 'missing provenance.java entries';
        return @errors;
    }
    if ( ref( $prov->{spec} ) ne 'ARRAY' || !@{ $prov->{spec} } ) {
        push @errors, 'missing provenance.spec entries';
    }
    return @errors unless defined $ref && length $ref;
    for my $citation ( @{ $prov->{java} } ) {
        my $error = check_java_citation($citation);
        push @errors, $error if defined $error;
    }
    return @errors;
}

sub check_java_citation {
    my ($j)      = @_;
    my $line_no  = $j->{line};
    my $relative = $j->{path};
    if (  !defined $line_no
        || ref $line_no
        || $line_no !~ / \A[1-9][0-9]{0,6}\z /x )
    {
        return 'provenance line must be a positive integer';
    }
    if (  !defined $relative
        || ref $relative
        || $relative !~ m{ \A(?:[\w.-]+/)*[\w.-]+\.java\z }ax
        || $relative =~ m{ (?:\A|/)\.\.?(?:/|\z) }x )
    {
        return 'provenance path must be relative';
    }
    if (  !defined $j->{contains}
        || ref $j->{contains}
        || !length $j->{contains} )
    {
        return 'provenance contains must be a non-empty string';
    }

    # Resolve source from the pinned commit, so checkout filters
    # and working-tree flags cannot change citation contents.
    my ( $source, $error ) = run_git( 'cat-file', 'blob', "$COMMIT:$relative" );
    if ( defined $error ) {
        return "provenance file unavailable in $COMMIT: $relative";
    }
    my @lines = split / \n /x, $source;
    my $line  = $lines[ $line_no - 1 ];
    if ( !defined $line ) {
        return "provenance line $j->{line} past EOF: $j->{path}";
    }
    chomp $line;
    if ( index( $line, $j->{contains} ) < 0 ) {
        return
"provenance mismatch $j->{path}:$j->{line}: expected '$j->{contains}'";
    }
    return;
}

sub check_i2np_checksum {
    my ( $payload, $checksum, $expected ) = @_;
    my $want = hex substr( sha256_hex($payload), 0, 2 );
    if (   ref($expected) eq 'HASH'
        && exists $expected->{checksum_valid}
        && !$expected->{checksum_valid} )
    {
        return
          sprintf( 'expected checksum mismatch but header matches %02x', $want )
          if $checksum == $want;
        return;
    }
    return sprintf( 'checksum %02x != SHA-256 prefix %02x', $checksum, $want )
      if $checksum != $want;
    return;
}

sub check_i2np_fixture {
    my ( $c, $bytes, $expectation ) = @_;
    my @errors;
    if ( length($bytes) < 16 ) {
        push @errors, 'shorter than the 16-byte I2NP header';
    }
    else {
        # I2NP header: type, message id, expiration, payload size,
        # then a one-byte checksum. Java defines that byte as the
        # first SHA-256 byte of the payload, so the fixture must
        # agree with its header.
        my ( $type, $msgid, $exp, $size, $chk ) = unpack 'C N Q> n C',
          substr( $bytes, 0, 16 );
        my $payload = substr( $bytes, 16 );
        if ( $expectation eq 'accept' ) {
            push @errors, "declared size $size != payload " . length($payload)
              if $size != length($payload);
            push @errors,
              check_i2np_checksum( $payload, $chk, $c->{expect}{value} );
        }
        my $ev = $c->{expect}{value};
        if ( $expectation eq 'accept' && ref($ev) eq 'HASH' ) {
            push @errors, "expect.value.type $ev->{type} != header type $type"
              if defined $ev->{type} && $ev->{type} != $type;
            push @errors, "expect.value.size $ev->{size} != header size $size"
              if defined $ev->{size} && $ev->{size} != $size;
            push @errors,
              "expect.value.message_id $ev->{message_id} != header id $msgid"
              if defined $ev->{message_id} && $ev->{message_id} != $msgid;
            push @errors,
"expect.value.expiration $ev->{expiration} != header expiration $exp"
              if defined $ev->{expiration} && $ev->{expiration} != $exp;
        }
    }
    return @errors;
}

sub check_i2cp_fixture {
    my ( $c, $bytes, $expectation ) = @_;
    my @errors;
    if ( length($bytes) < 5 ) {
        push @errors, 'shorter than the 5-byte I2CP length/type header';
    }
    else {
        my ( $len, $type ) = unpack 'N C', substr( $bytes, 0, 5 );
        if ( $expectation eq 'accept' && 5 + $len != length($bytes) ) {
            push @errors,
                "I2CP length $len does not match "
              . ( length($bytes) - 5 )
              . ' body bytes';
        }
        my $ev = $c->{expect}{value};
        if ( $expectation eq 'accept' && ref($ev) eq 'HASH' ) {
            push @errors, "expect.value.type $ev->{type} != I2CP type $type"
              if defined $ev->{type} && $ev->{type} != $type;
            push @errors,
              "expect.value.length $ev->{length} != I2CP length $len"
              if defined $ev->{length} && $ev->{length} != $len;
        }
    }
    return @errors;
}

sub static_checks {
    my ( $c, $bytes ) = @_;
    my @errors;
    my $kind        = $c->{kind}        // '';
    my $expectation = $c->{expectation} // '';
    push @errors, 'format must be hex or raw'
      unless ( $c->{format} // '' ) =~ / \A(?:hex|raw)\z /x;
    if ( $expectation ne 'accept' && $expectation ne 'reject' ) {
        push @errors, 'expectation must be accept or reject';
    }
    if ( $kind eq 'i2np' ) {
        push @errors, check_i2np_fixture( $c, $bytes, $expectation );
    }
    elsif ( $kind eq 'i2cp' ) {
        push @errors, check_i2cp_fixture( $c, $bytes, $expectation );
    }
    elsif ( $kind eq 'sam' ) {
        push @errors, 'SAM fixtures must be raw text' if $c->{format} ne 'raw';
    }
    else {
        push @errors, "unknown kind '$kind'";
    }
    return @errors;
}

sub canonical {
    my ($data) = @_;

    # Sorted keys make the comparison independent of hash order, which
    # the pretty-printed expectation in a case file does not control.
    return JSON::PP->new->canonical->encode($data);
}

sub collect_harness_output {
    my ($ph)      = @_;
    my $out       = '';
    my $too_large = 0;

    # Cap the collected output so a runaway harness cannot exhaust
    # memory; a truncated case is reported instead of being compared.
    while (1) {
        my $chunk;
        my $read = read( $ph, $chunk, 65536 );
        last if !$read;
        if ( length($out) + $read > 1048576 ) {
            $too_large = 1;
            last;
        }
        $out .= $chunk;
    }
    return ( $out, $too_large );
}

sub run_binary {
    my ( $bin, $c, $bytes ) = @_;
    my ( $input, $temp );
    eval {
        $temp = File::Temp->new(
            TEMPLATE => 'openi2pd-vector-XXXXXX',
            SUFFIX   => '.bin',
            UNLINK   => 1,
        );
        $input = File::Spec->rel2abs( $temp->filename );
        binmode $temp;
        print {$temp} $bytes or croak "write: $!";
        close $temp          or croak "close: $!";
        1;
    } or return ( undef, "cannot stage decoded fixture input: $@" );
    my $pid = open my $ph, '-|', $bin, '--case', $c->{id}, $input
      or return ( undef, "cannot execute $bin: $!" );
    my ( $out, $too_large, $closed, $wait_status );
    my $collect = sub {
        ( $out, $too_large ) = collect_harness_output($ph);

        # Stop a writer blocked on a full pipe before waiting for close, so
        # the output cap is reported instead of the alarm timeout.
        kill 'KILL', $pid if $too_large;
        $closed      = close $ph;
        $wait_status = $?;
    };
    my $timed_out = 0;
    eval {
        local $SIG{ALRM} = sub { die "vector harness timeout\n"; };
        alarm 30;
        $collect->();
        alarm 0;
        1;
    } or do {
        alarm 0;
        $timed_out = 1;
    };
    if ($timed_out) {
        kill 'KILL', $pid;
        close $ph;
        waitpid $pid, 0;
        return ( undef, 'harness exceeded the 30 second deadline' );
    }
    return ( undef, 'harness output is too large' ) if $too_large;
    return ( undef, 'cannot reap harness process' ) if $wait_status < 0;
    my $signal = $wait_status & 127;

    if ($signal) {
        return ( undef, 'harness terminated abnormally' )
          if $^O eq 'MSWin32' || $signal == 127;
        return ( undef, "harness terminated by signal $signal" );
    }
    my $status = $wait_status >> 8;
    return ( undef, "harness exited $status" ) if $status != 0;
    return ( undef, 'cannot close harness output' ) unless $closed;
    my $got = eval { JSON::PP->new->decode($out) };
    return ( undef, 'harness output is not JSON: ' . ( $@ =~ s/ \s+\z //rx ) )
      unless defined $got;
    return ( $got, undef );
}

sub check_reference_option {
    my $ref_state = 0;
    if ( defined $reference && length $reference ) {
        $ref_state = validate_reference();
        exit 2 if $ref_state == 2;
    }
    elsif ($require_reference) {
        print STDERR
"no fixture reference checkout: set I2P_JAVA_FIXTURE_REFERENCE or pass --reference\n";
        exit 2;
    }
    else {
        print
"reference: not supplied; skipping tag/commit and provenance line checks\n";
    }
    return $ref_state;
}

my $ref_state = check_reference_option();
my @cases     = load_cases();
@cases = grep { $_->{id} eq $case } @cases if defined $case && length $case;
if ( !@cases ) {
    print STDERR "no matching cases\n";
    exit 2;
}

if ($list) {
    for my $c (@cases) {
        printf "%-38s %-9s %-7s %s\n", $c->{id}, $c->{kind}, $c->{expectation},
          ( defined $c->{known_gap} ? 'known-gap' : '' );
    }
    exit 0;
}

my ( $ok, $failed, $known, $unexpected_pass, $executed ) = ( 0, 0, 0, 0, 0 );

sub compare_case {
    my ( $c, $bytes ) = @_;
    if ( !defined $binary || !length $binary ) {
        printf "STATIC-OK %-38s %s\n", $c->{id},
          ( defined $c->{known_gap} ? '[known gap]' : '' );
        if   ( defined $c->{known_gap} ) { ++$known; }
        else                             { ++$ok; }
        return;
    }

    if ( !-x $binary ) {
        printf "FAIL %s\n  - harness is not executable: %s\n", $c->{id},
          $binary;
        ++$failed;
        return;
    }

    my ( $got, $err ) = run_binary( $binary, $c, $bytes );
    ++$executed;
    if ( defined $err ) {
        printf "FAIL %s\n  - %s\n", $c->{id}, $err;
        ++$failed;
        return;
    }
    my $same = canonical($got) eq canonical( $c->{expect} );
    if ($same) {
        if ( defined $c->{known_gap} ) {
            printf "UNEXPECTED-PASS %-30s %s\n", $c->{id}, $c->{known_gap};
            ++$unexpected_pass;
        }
        else {
            printf "PASS %-38s\n", $c->{id};
            ++$ok;
        }
    }
    elsif ( defined $c->{known_gap} ) {
        printf "KNOWN-GAP %-34s %s\n", $c->{id}, $c->{known_gap};
        ++$known;
    }
    else {
        printf "FAIL %s\n", $c->{id};
        print "  expected: ", canonical( $c->{expect} ), "\n";
        print "  actual:   ", canonical($got),           "\n";
        ++$failed;
    }
    return;
}

sub validate_case {
    my ($c) = @_;
    my @errors;
    for
      my $field (qw(id kind input format sha256 expectation expect provenance))
    {
        push @errors, "missing field $field" unless exists $c->{$field};
    }
    if (@errors) {
        printf "FAIL %s\n", $c->{id} // $c->{_path};
        print "  - $_\n" for @errors;
        ++$failed;
        return;
    }
    if (  !defined $c->{input}
        || ref $c->{input}
        || $c->{input} =~ m{ \A/ }x
        || $c->{input} =~ m{ (?:\A|/)\.\.(?:/|\z) }x )
    {
        printf "FAIL %s\n  - input path must be relative\n", $c->{id};
        ++$failed;
        return;
    }
    my $input = File::Spec->catfile( $c->{_dir}, $c->{input} );
    my $bytes;
    eval { $bytes = read_input( $input, $c->{format} ); 1 } or do {
        printf "FAIL %s\n  - %s\n", $c->{id}, $@;
        ++$failed;
        return;
    };
    my $sha = sha256_hex($bytes);
    push @errors, "sha256 $sha != manifest $c->{sha256}"
      if $sha ne $c->{sha256};
    push @errors, check_provenance( $c, $ref_state ? $reference : undef );
    push @errors, static_checks( $c, $bytes );

    if (@errors) {
        printf "FAIL %s\n", $c->{id};
        print "  - $_\n" for @errors;
        ++$failed;
        return;
    }

    compare_case( $c, $bytes );
    return;
}

validate_case($_) for @cases;

printf
"\n%d case(s): %d static/vector ok, %d failed, %d known gap, %d unexpected pass\n",
  scalar(@cases), $ok, $failed, $known, $unexpected_pass;
if ( !defined $binary || !length $binary ) {
    print "differential cases not executed: no --binary supplied\n";
}
else {
    print "differential cases executed: $executed\n";
}
exit( $failed || $unexpected_pass ? 1 : 0 );

=head1 NAME

check-vectors.pl - validate the interoperability fixtures and provenance

=head1 SYNOPSIS

    perl tests/interop/check-vectors.pl [options]

=head1 OPTIONS

=over 4

=item --reference DIR

Validate the historical corpus against an I2P Java 2.13.0 checkout: tag,
commit and a clean working tree are required before comparing provenance
line references against the committed Java blobs.

=item --require-reference

Fail instead of skipping when no reference checkout is available.

=item --binary PATH

Run an external C++ harness per case as C<PATH --case ID INPUT>, where
INPUT is an absolute path to a private temporary file holding the decoded
fixture bytes. The harness must print one JSON object on STDOUT; its output
is capped at 1 MiB.

=item --vectors DIR

Fixture root, default F<tests/interop/vectors>.

=item --case ID

Restrict the run to one identifier.

=item --list

Print case identifiers, kind and expectation from the manifests without
reading the fixture input bytes.

=back

=head1 ENVIRONMENT

C<I2P_JAVA_FIXTURE_REFERENCE> supplies the default reference checkout.
C<GIT> overrides the git executable, but only an absolute path to an
executable file is accepted; otherwise git is resolved from absolute C<PATH>
entries only.

=head1 FILE FORMAT

Every F<*.case.json> below the fixture root describes one case and must carry
C<id>, C<kind>, C<input>, C<format>, C<sha256>, C<expectation>, C<expect> and
C<provenance>. The input path must be relative to the case file (absolute
paths and C<..> are refused) and its SHA-256 must match the manifest.
C<format> is C<hex> or C<raw>; C<kind> is C<i2np>, C<i2cp> or C<sam>.
C<expectation> is C<accept> or C<reject>; C<known_gap> optionally records a
documented divergence. Structural checks are per kind: the I2NP length field
and checksum, the I2CP length framing, and raw text for SAM.

=head1 OUTPUT AND EXIT STATUS

One line per case (C<STATIC-OK>, C<PASS>, C<FAIL>, C<KNOWN-GAP> or
C<UNEXPECTED-PASS>) followed by a summary. Exit 0 when no case failed or
unexpectedly passed, 1 when at least one case failed or unexpectedly passed,
and 2 for bad arguments, a rejected reference checkout or a selection that
matches no case. A known gap remains informational, while an unexpected pass
requires review and removal of the stale C<known_gap> marker. Without
C<--binary> the script states that differential cases were not executed.

=head1 DEPENDENCIES

Core Perl only (strict, warnings, Getopt::Long, Digest::SHA, JSON::PP,
File::Find, File::Spec, File::Temp, File::Basename, Cwd, 5.016), plus git when
a reference checkout is validated. The harness is an external program
supplied by the operator.

=head1 SECURITY AND PORTABILITY

The reference tree is only read; a writable checkout produces a warning
because the corpus must stay comparable. Nothing is downloaded, the git
executable never comes from a relative path, and no credential, key or
private material is part of a fixture. All modules are in the OpenBSD base
interpreter.
