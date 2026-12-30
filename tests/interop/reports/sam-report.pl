#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
# Convert an isolated SAM comparison into supervisor evidence. Never start peers.
use 5.016;
use strict;
use warnings;
use JSON::PP;
use Fcntl qw(O_WRONLY O_CREAT O_EXCL);

sub validate_inputs {
    my ( $status, $native, $java, $metadata ) = @_;
    my ( $os, $arch, $compiler, $provider, $seconds ) = @{$metadata};
    if ( $native !~ /\A[0-9a-f]{40}\z/x || $native eq ( '0' x 40 ) ) {
        die "invalid native revision\n";
    }
    die "unexpected Java revision\n"
      unless $java eq 'a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7';
    die "expected distinct project revisions\n" if $native eq $java;
    for my $label ( $os, $arch, $compiler, $provider ) {
        die "invalid build metadata\n"
          unless $label =~ /\A[A-Za-z0-9._+-]{1,64}\z/x;
    }
    if ( $status !~ /\A(?:0|[1-9][0-9]{0,2})\z/x || $status > 255 ) {
        die "invalid probe status\n";
    }
    if ( $seconds !~ /\A(?:0|[1-9][0-9]{0,3})\z/x || $seconds > 3600 ) {
        die "invalid duration\n";
    }
    return;
}

sub expected_contract {
    my ($stream) = @_;
    # Pin the complete ordered contract independently of the reported
    # expectations.
    my @rows = (
        [ 'MIN=3 MAX=3',       '3.0' ],
        [ 'MIN=3.0 MAX=3',     '3.0' ],
        [ 'MIN=3.0.0 MAX=3',   'NOVERSION' ],
        [ 'MIN=3.0 MAX=3.1.5', '3.1' ],
        [ 'MIN=3.2 MAX=3.2.0', '3.2' ],
        [ 'MIN=3.2.0 MAX=3.2', 'NOVERSION' ],
        [ 'MIN=3.2.0 MAX=3.3', '3.3' ],
        [ 'MIN=3.3.0',         'NOVERSION' ],
    );
    if ($stream) {
        # Independent of the probe's case table. Include both binary
        # prefixes, not just the 256 numbered blocks of 258 bytes in each
        # direction.
        @rows = (
            [ 'java-to-native',   31001, 41001 ],
            [ 'native-to-java',   31002, 41002 ],
            [ 'java-to-java',     31003, 41003 ],
            [ 'native-to-native', 31004, 41004 ],
        );
    }
    return \@rows;
}

sub read_evidence {
    my ($path) = @_;
    return '' if !-f $path || -l $path;
    open my $fh, '<:raw', $path or return '';
    my $data = '';
    while ( length($data) <= 4096 ) {
        my $n = read $fh, my $chunk, 4097 - length($data);
        return '' unless defined $n;
        last unless $n;
        $data .= $chunk;
    }
    return '' unless close $fh;
    return length($data) <= 4096 ? $data : '';
}

sub evaluate_stream_rows {
    my ( $valid_header, $lines, $expected_rows ) = @_;
    my @cases;
    my ( $invalid, $failures ) = ( 0, 0 );
    for my $i ( 0 .. $#{$expected_rows} ) {
        my ( $route, $from, $to ) = @{ $expected_rows->[$i] };
        my $row = {
            route => $route, from_port => $from, to_port => $to,
            expected_bytes_per_direction => 66_059, result => 'INFRASTRUCTURE_ERROR',
        };
        push @cases, $row;
        my $line = join "\t", $route, $from, $to, 66_059, 66_059, 'PASS';
        if ( !$valid_header || !defined $lines->[$i] || $lines->[$i] ne $line ) {
            $invalid = 1;
            next;
        }
        $row->{forward_bytes} = $row->{reverse_bytes} = 66_059;
    }
    return ( \@cases, $invalid, $failures );
}

sub evaluate_hello_rows {
    my ( $valid_header, $lines, $expected_rows, $reply ) = @_;
    my @cases;
    my ( $invalid, $failures ) = ( 0, 0 );
    for my $i ( 0 .. $#{$expected_rows} ) {
        my ( $bounds, $expected ) = @{ $expected_rows->[$i] };
        my $row = { bounds => $bounds, expected => $expected, result => 'INFRASTRUCTURE_ERROR' };
        push @cases, $row;
        my $prefix = "$bounds\t$expected";
        my $pattern = qr/\A\Q$prefix\E\t($reply)\t($reply)\z/x;
        if ( $valid_header && defined $lines->[$i] && $lines->[$i] =~ $pattern ) {
            my ( $j, $n ) = ( $1, $2 );
            # The probe reads at most 128 bytes including the HELLO prefix and LF.
            if ( grep { length("HELLO REPLY RESULT=OK VERSION=$_\n") > 128 } ( $j, $n ) ) {
                $invalid = 1;
                next;
            }
            $row->{java} = $j;
            $row->{native} = $n;
            if ( $j ne $expected || $n ne $expected ) {
                $row->{result} = 'FAIL';
                ++$failures;
            }
        }
        else {
            $invalid = 1;
            next;
        }
    }
    return ( \@cases, $invalid, $failures );
}

sub finalize_verdicts {
    my ( $stream, $status, $failures, $cases, $invalid ) = @_;
    # Keep observed mismatches even if a later request failed. Incomplete
    # runs cannot establish a passing result for any of the other cases.
    $invalid = 1 if $status != ( $failures ? 1 : 0 );
    my $errors = 0;
    for my $row ( @{$cases} ) {
        next if $row->{result} eq 'FAIL';
        if   ($invalid) { ++$errors }
        else            { $row->{result} = 'PASS' }
    }
    my $result = $invalid ? 'INFRASTRUCTURE_ERROR' : $failures ? 'FAIL' : 'PASS';
    if ( $stream && $status == 124 ) {
        # The stream driver publishes its rows together. An expired
        # deadline cannot attribute a timeout to every individual
        # unobserved route.
        $result = 'TIMEOUT';
        $_->{result} = 'INCONCLUSIVE' for @{$cases};
    }
    return ( $invalid, $errors, $result );
}

sub build_documents {
    my ( $stream, $meta, $cases, $summary ) = @_;
    my ( $failures, $errors, $result, $scenario, $operation, $seconds ) = @{$summary};
    my $json = JSON::PP->new->canonical->pretty->encode( { %{$meta}, cases => $cases } );
    my $tests = scalar @{$cases};
    my $xml = qq{<testsuite name="$scenario" tests="$tests" failures="$failures" errors="$errors" time="$seconds">\n<properties>\n};
    my $md = "## SAM $operation ($result)\n\n";
    # Only allowlisted ASCII values and fixed contract strings reach XML or
    # Markdown.
    for my $key ( sort keys %{$meta} ) {
        $xml .= qq{<property name="$key" value="$meta->{$key}"/>\n};
        $md .= "- $key = $meta->{$key}\n";
    }
    $xml .= "</properties>\n";
    $md .= $stream
      ? "\n| Connector to acceptor | Ports | Forward bytes | Reverse bytes | Result |\n"
      : "\n| Bounds | Expected | Java | Native | Result |\n";
    $md .= "|---|---|---|---|---|\n";
    for my $row ( @{$cases} ) {
        if ($stream) {
            my ( $route, $from, $to, $sent, $received, $verdict ) =
              @{$row}{qw(route from_port to_port forward_bytes reverse_bytes result)};
            $sent //= '-';
            $received //= '-';
            $md .= "| $route | $from to $to | $sent | $received | $verdict |\n";
            $xml .= qq{<testcase classname="SAM.STREAM" name="$route">};
            $xml .= qq{<error message="Unconfirmed stream exchange ($result)"/>}
              if $verdict ne 'PASS';
            $xml .= "</testcase>\n";
            next;
        }
        my ( $bounds, $expected, $j, $n, $verdict ) =
          @{$row}{qw(bounds expected java native result)};
        $j //= '-';
        $n //= '-';
        $md .= "| $bounds | $expected | $j | $n | $verdict |\n";
        $xml .= qq{<testcase classname="SAM.HELLO" name="$bounds">};
        $xml .= qq{<failure message="Expected $expected, Java $j, native $n"/>}
          if $verdict eq 'FAIL';
        $xml .= qq{<error message="Missing, malformed or inconsistent probe evidence"/>}
          if $verdict eq 'INFRASTRUCTURE_ERROR';
        $xml .= "</testcase>\n";
    }
    $xml .= "</testsuite>\n";
    return ( $json, $xml, $md );
}

sub write_artifacts {
    my ( $dir, $json, $xml, $md ) = @_;
    mkdir $dir, 0700 or die "cannot create new output directory\n";
    for my $artifact ( [ 'sam.json', $json ], [ 'sam.xml', $xml ], [ 'sam.md', $md ] ) {
        my ( $file, $body ) = @{$artifact};
        sysopen my $out, "$dir/$file", O_WRONLY | O_CREAT | O_EXCL, 0600
          or die "cannot create $file\n";
        print {$out} $body or die "cannot write $file\n";
        close $out or die "cannot close $file\n";
    }
    return;
}

my $stream = @ARGV && $ARGV[0] eq '--stream';
shift @ARGV if $stream;
@ARGV == 10
  or die "usage: sam-report.pl [--stream] TSV NEW_DIR STATUS NATIVE_SHA JAVA_SHA PLATFORM ARCH COMPILER PROVIDER SECONDS\n";
my ( $input, $dir, $status, $native, $java, $os, $arch, $compiler, $provider, $seconds ) = @ARGV;
validate_inputs( $status, $native, $java,
    [ $os, $arch, $compiler, $provider, $seconds ] );
my $expected_rows = expected_contract($stream);
my @lines = split /\n/x, read_evidence($input), -1;
my $header = shift @lines;
my $expected_header = $stream
  ? "case\tfrom_port\tto_port\tforward_bytes\treverse_bytes\tresult"
  : "case\texpected\tjava\tnative";
my $valid_header = defined $header && $header eq $expected_header;
my $trailing = pop @lines;
my $invalid = !$valid_header || !defined $trailing || $trailing ne ''
  || @lines != @{$expected_rows};
my $reply = qr/(?:[0-9]+\.[0-9]+|INVALID|NOVERSION)/x;
my ( $cases, $row_invalid, $failures ) = $stream
  ? evaluate_stream_rows( $valid_header, \@lines, $expected_rows )
  : evaluate_hello_rows( $valid_header, \@lines, $expected_rows, $reply );
$invalid = 1 if $row_invalid;
my ( $errors, $result );
( $invalid, $errors, $result ) =
  finalize_verdicts( $stream, $status, $failures, $cases, $invalid );
my $scenario = $stream ? 'TEST-0439' : 'TEST-0424';
my $operation = $stream ? 'STREAM' : 'HELLO';
my %meta = (
    scenario => $scenario, java_sha => $java, native_sha => $native,
    platform => $os, architecture => $arch, compiler => $compiler, provider => $provider,
    topology => 'isolated-loopback', roles => 'Perl-client.Java-and-native-bridges',
    configuration => 'SAM-HELLO-no-auth', probe_status => 0 + $status,
    duration_seconds => 0 + $seconds, result => $result,
);
if ($stream) {
    $meta{roles} = 'SAM-connector-and-acceptor';
    $meta{configuration} = 'SAM-3.2-STREAM-netid-42';
}
my ( $json, $xml, $md ) = build_documents(
    $stream, \%meta, $cases, [ $failures, $errors, $result, $scenario,
        $operation, $seconds ]
);
write_artifacts( $dir, $json, $xml, $md );
exit( $invalid ? 2 : $failures ? 1 : 0 );
