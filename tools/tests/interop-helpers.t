#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
# Helper regressions run only in manual CI.
use 5.016;
use strict;
use warnings;
use Test::More;
use FindBin qw($Bin);
use lib "$Bin/../../tests/interop/lib";
use Openi2pd::InteropIsolation ();
use File::Spec;
use File::Temp qw(tempdir tempfile);
use IPC::Open3 qw(open3);
use IO::Socket::INET;
use JSON::PP qw(decode_json);
use POSIX ();
use Errno qw(EINTR);

my $root      = File::Spec->rel2abs( File::Spec->catdir( $Bin, '..', '..' ) );
my $temporary = tempdir( CLEANUP => 1 );

sub invoke {
    my ( $name, @arguments ) = @_;
    my ( $output, $output_path ) = tempfile( DIR => $temporary );
    my ( $errors, $error_path )  = tempfile( DIR => $temporary );
    binmode $output;
    binmode $errors;
    my $pid = open3(
        my $input,
        '>&' . fileno($output),
        '>&' . fileno($errors),
        $^X,
        File::Spec->catfile( $root, 'tests', 'interop', $name ), @arguments
    );
    close $input;
    my $waited;
    do { $waited = waitpid( $pid, 0 ) } while $waited < 0 && $! == EINTR;
    $waited == $pid or die "wait for helper failed\n";
    my $status = $?;
    seek $output, 0, 0 or die "rewind output failed\n";
    seek $errors, 0, 0 or die "rewind errors failed\n";
    local $/ = undef;
    my $out = <$output> // '';
    my $err = <$errors> // '';
    close $output;
    close $errors;

    # Perl's wait word preserves shifted exit values on Win32 without
    # requiring the unimplemented POSIX::WIFEXITED helper there.
    my $signal = $status & 127;
    my $code =
        $status < 0                        ? 255
      : !$signal                           ? $status >> 8
      : $^O ne 'MSWin32' && $signal != 127 ? 128 + $signal
      :                                      255;
    return ( $code, $out, $err );
}

sub fixture {
    my ( $name, $data ) = @_;
    my $path = File::Spec->catfile( $temporary, $name );
    open my $file, '>:raw', $path or die "create fixture failed\n";
    print {$file} $data or die "write fixture failed\n";
    close $file         or die "close fixture failed\n";
    return $path;
}
sub test_cli_contracts {
    my ( $code, $out, $err );
    my $valid =
      fixture( 'quoted space.hex', "# comment\n \t# indented\n00 41 ff\n" );
    ( $code, $out, $err ) = invoke( 'hex-to-binary.pl', $valid );
    is( $code, 0,                      'valid commented hexadecimal succeeds' );
    is( $out,  pack( 'H*', '0041ff' ), 'stdout is exact binary including NUL' );
    is( $err,  '',                     'valid conversion has no diagnostics' );
    for my $bad ( '0', 'zz', '00#inline' ) {
        ( $code, $out, $err ) =
          invoke( 'hex-to-binary.pl', fixture( 'bad.hex', $bad ) );
        isnt( $code, 0, 'malformed hexadecimal fails' );
        is( $out, '', 'failure publishes no partial binary' );
    }
    ( $code, $out, $err ) = invoke('hex-to-binary.pl');
    isnt( $code, 0, 'missing conversion operand fails' );
    my $secret = fixture( 'request.txt', "SAM SECRET_SENTINEL\n" );
    for my $host ( 'example.invalid', '127.0.0.2', '::1' ) {
        ( $code, $out, $err ) =
          invoke( 'sam-stream-send.pl', $host, 17656, $secret );
        isnt( $code, 0, 'nonapproved endpoint fails before networking' );
        unlike( $out . $err, qr/ SECRET_SENTINEL /x, 'request remains private' );
    }
    ( $code, $out, $err ) = invoke( 'sam-stream-send.pl', '127.0.0.1', 17656,
        fixture( 'oversized-request.txt', 'x' x 65537 ) );
    isnt( $code, 0, 'oversized request fails before connecting' );
    like( $err, qr/ SAM\ fixture\ exceeds\ limit /x,
        'request bound is explicit' );
    is( $out, '', 'oversized request has no published content' );
    ( $code, $out, $err ) =
      invoke( 'sam-stream-send.pl', '127.0.0.1', 17656, $secret );
    isnt( $code, 0, 'non-HELLO request fails before networking' );
    unlike(
        $out . $err,
        qr/ SECRET_SENTINEL /x,
        'invalid request diagnostics are private'
    );
    # Invalid arguments must fail before the probe publishes even its header.
    for my $ports ( [ 0, 1 ], [ 1, 65_536 ], [ '01', 2 ], [ 3, '4x' ] ) {
        ( $code, $out, $err ) = invoke( 'sam-version-probe.pl', @{$ports} );
        isnt( $code, 0, 'malformed SAM port rejected' );
        like( $err, qr/ invalid\ SAM\ port /x,
            'argument failure before connect' );
        is( $out, '', 'no probe output on argument failure' );
    }
    ( $code, $out, $err ) = invoke( 'sam-version-probe.pl', 28_657, 28_657 );
    isnt( $code, 0, 'one listener cannot establish differential coverage' );
    like( $err, qr/ distinct\ SAM\ ports /x, 'listener collision diagnosed' );
    is( $out, '', 'no evidence for duplicate ports' );
    ( $code, $out, $err ) = invoke( 'sam-version-probe.pl', 28_656, 28_657 );
    isnt( $code, 0, 'swapped SAM roles are rejected' );
    like( $err, qr/expected\ Java\ and\ native\ SAM\ listeners/x,
        'role error before connect' );
    is( $out, '', 'no evidence for swapped roles' );
    return;
}

sub test_preflight_contracts {
    # A valid snapshot alone cannot authorize network access. The production
    # preflight separately checks the named network namespace of this process.
    my @privileges = (
        'Uid: 1001 1001 1001 1001', 'Gid: 1002 1002 1002 1002',
        'Groups:', 'NoNewPrivs: 1',
        map { "$_: 0000000000000000" } qw(CapInh CapPrm CapEff CapBnd CapAmb)
    );
    Openi2pd::InteropIsolation::check_privileges(@privileges);
    Openi2pd::InteropIsolation::check_interfaces( 'Inter-| Receive', '  lo: 0 0' );
    for my $index ( 0 .. $#privileges ) {
        my @missing = @privileges;
        splice @missing, $index, 1;
        my @dirty = @privileges;
        if ( $index < 2 ) {
            $dirty[$index] =~ s/ \d+ \z /0/x;
        }
        elsif ( $index == 2 ) {
            $dirty[$index] .= ' 1002';
        }
        elsif ( $index == 3 ) {
            $dirty[$index] = 'NoNewPrivs: 0';
        }
        else {
            $dirty[$index] =~ s/ 0 \z /1/x;
        }
        for my $bad ( \@missing, \@dirty, [ @privileges, $privileges[$index] ] ) {
            my $accepted = eval {
                Openi2pd::InteropIsolation::check_privileges( @{$bad} );
                1;
            };
            ok( !$accepted,
                'missing, privileged or duplicated process field denied' );
        }
    }
    for my $bad ( [], ['eth0: 0'], [ 'lo: 0', 'eth0: 0' ], [ 'lo: 0', 'lo: 0' ] ) {
        my $accepted = eval {
            Openi2pd::InteropIsolation::check_interfaces( @{$bad} );
            1;
        };
        ok( !$accepted, 'only a single loopback interface is accepted' );
    }
    return;
}

sub test_proxy_contracts {
    my ( $code, $out, $err );
    my $b32 = ( 'a' x 52 ) . '.b32.i2p';
    for my $args (
        [qw(serve-http 28701 openi2pd-native-http-ok)],
        [qw(serve-tcp 28802 openi2pd-java-tcp-ok)],
        [ 'http-proxy', '127.0.0.1', 28711, $b32, 8080, 'openi2pd-java-http-ok', 150 ],
        [ 'http-proxy', '127.0.0.1', 28811, $b32, 9090, 'openi2pd-java-http-ok', 150 ],
        [ 'socks', '127.0.0.1', 28713, $b32, 9090, 'openi2pd-native-tcp-ok', 150 ],
        [ 'socks', '127.0.0.1', 28812, ( 'a' x 51 ) . 'b.b32.i2p', 9090, 'openi2pd-java-tcp-ok', 150 ],
        [qw(tcp-tunnel 127.0.0.1 7656 openi2pd-java-tcp-ok 150)],
        [qw(tcp-tunnel 127.0.0.1 28813 openi2pd-native-tcp-ok 150)],
        [qw(socks-negative 127.0.0.1 28712 10.0.0.1 80 30 native)],
        [qw(socks-negative 127.0.0.1 28712 127.0.0.1 28801 30 java)],
        [qw(http-negative 127.0.0.1 28812 192.0.2.1 80 30 native)],
        [qw(http-negative 127.0.0.1 28811 10.0.0.2 80 30 native)],
        [qw(http-negative 127.0.0.1 28811 127.0.0.1 7656 30 native)]
      )
    {
        ( $code, $out, $err ) = invoke( 'proxy-service-probe.pl', @{$args} );
        is( $code, 2, 'reject unassigned proxy endpoint or wrong client side' );
        like( $err, qr/usage:\ proxy-service-probe\.pl/x,
            'usage error before networking' );
        is( $out, '', 'no proxy observations on usage error' );
    }

    my $proxy_probe =
      File::Spec->catfile( $root, 'tests', 'interop', 'proxy-service-probe.pl' );
    require $proxy_probe;
    my $java_refusal = "\x05\x02\x00\x03\x07" . "0.0.0.0\0\0"
      . "\x05\x04\x00\x03\x07" . "0.0.0.0\0\0";
    for my $target (
        [ '127.0.0.1', 28801, "\x05\x02\x00\x03\x09" . "127.0.0.1\x70\x81" ],
        [ '10.0.0.1',     80, "\x05\x02\x00\x03\x08" . "10.0.0.1\x00\x50" ],
        [ '192.0.2.1',    80, "\x05\x08\x00\x03\x09" . "192.0.2.1\x00\x50" ]
      )
    {
        my ( $host, $port, $native_refusal ) = @{$target};
        my ($wire) = Openi2pd::ProxyServiceProbe::expected_socks_refusal( $host,
            $port, 'native' );
        is( $wire, $native_refusal, "native refusal echoes $host and port" );
        my $java_port = $host eq '127.0.0.1' ? 28701 : 80;
        ($wire) = Openi2pd::ProxyServiceProbe::expected_socks_refusal( $host,
            $java_port, 'java' );
        is( $wire, $java_refusal, "Java sends both refusals for $host" );
    }
    return;
}

# Preload the response in the parser's buffer. Only the next read can see
# the pipe's bytes, independent of scheduler or socket coalescing.
sub proxy_tail {
    my ($bytes) = @_;
    pipe my $reader, my $writer or die "open proxy fixture pipe failed\n";
    if ( length $bytes ) {
        my $written = syswrite $writer, $bytes;
        ( defined $written && $written == length $bytes )
          or die "write proxy tail failed\n";
    }
    close $writer or die "close proxy tail failed\n";
    return $reader;
}

my $stream = File::Spec->catfile( 'clients', 'sam-stream-exchange.pl' );
my $stream_probe = File::Spec->catfile( $root, 'tests', 'interop', $stream );
require $stream_probe;

subtest 'SAM public identity and session framing' => sub {
    # Synthetic Base64 shapes only. Exercise the boundary where the last
    # certificate byte shares a quartet with the start of the private suffix.
    my $prefix = 'A' x 512;
    my $tail = ( 'B' x 383 ) . 'Q==';
    my $status = 'SESSION STATUS RESULT=OK DESTINATION=' . $prefix;
    my $session_record = $status . 'BQAEAAcAAP' . $tail . "\n";
    my $public = $prefix . 'BQAEAAcAAA==';
    my $reply = "NAMING REPLY RESULT=OK NAME=ME VALUE=$public\n";
    my $actual = Openi2pd::SAMStreamExchange::session_prefix($session_record);
    ok( $actual eq $prefix, 'session parser retains only the public prefix' );
    ok( Openi2pd::SAMStreamExchange::named_destination( $reply, $actual ) eq $public,
        'NAMING must return the public destination for that session' );
    for my $bad (
        $status . 'BQAEAAcAAQ' . $tail . "\n",
        $status . 'BQAEAAcAAP' . ( 'B' x 383 ) . "B==\n",
        $status . "BQAEAAcAAA==\n",
        substr( $session_record, 0, -1 ),
        $session_record . "REPLY_SECRET\n"
      )
    {
        my $accepted = eval { Openi2pd::SAMStreamExchange::session_prefix($bad); 1 };
        my $error = $@;
        ok( !$accepted, 'reject malformed certificate, private suffix or line end' );
        ok( $error !~ /REPLY_SECRET|A{32}|B{32}/x, 'session error contains no peer material' );
    }
    for my $bad (
        "NAMING REPLY RESULT=OK NAME=ME VALUE=" . ( 'B' x 512 ) . "BQAEAAcAAA==\n",
        "NAMING REPLY RESULT=OK NAME=OTHER VALUE=$public\n",
        $reply . "REPLY_SECRET\n"
      )
    {
        my $accepted = eval { Openi2pd::SAMStreamExchange::named_destination( $bad, $actual ); 1 };
        my $error = $@;
        ok( !$accepted, 'reject a different destination, name or trailing field' );
        ok( $error !~ /REPLY_SECRET|A{32}|B{32}/x, 'naming error contains no peer material' );
    }
    my $payload = Openi2pd::SAMStreamExchange::payload(17);
    is( length($payload), 66_048, 'numbered body exceeds the native SAM send window' );
    my $octets = pack 'C*', 0 .. 255;
    ok( substr( $payload, 0, 258 ) eq "\x11\x00" . $octets
          && substr( $payload, -258 ) eq "\x11\xff" . $octets,
        'direction tag, block number and all byte values survive' );
    done_testing();
};

subtest 'SAM peer header, binary prefix and exact EOF' => sub {
    plan skip_all => 'Linux fixture requires selectable pipes' unless $^O eq 'linux';
    my $header = "peer FROM_PORT=31001 TO_PORT=41001\n";
    my $binary = "\x00\xff\r\nPING\n" . pack( 'n', 31001 );
    my $reader = proxy_tail( $header . $binary );
    Openi2pd::SAMStreamExchange::expect_line( $reader, $header );
    Openi2pd::SAMStreamExchange::expect_bytes( $reader, $binary );
    Openi2pd::SAMStreamExchange::expect_eof($reader);
    pass('coalesced binary prefix is never parsed as a second command');
    for my $bad (
        "peer FROM_PORT=41001 TO_PORT=31001\n" . $binary,
        "other FROM_PORT=31001 TO_PORT=41001\n" . $binary,
        "STREAM STATUS RESULT=TIMEOUT MESSAGE=REPLY_SECRET\n",
        ( 'x' x 1024 ) . "\n",
        $header . substr( $binary, 1 ),
        $header . substr( $binary, 0, -1 ),
        $header . $binary . "\x00"
      )
    {
        my $input = proxy_tail($bad);
        my $accepted = eval {
            Openi2pd::SAMStreamExchange::expect_line( $input, $header );
            Openi2pd::SAMStreamExchange::expect_bytes( $input, $binary );
            Openi2pd::SAMStreamExchange::expect_eof($input);
            1;
        };
        my $error = $@;
        ok( !$accepted, 'reject wrong peer, port, framing, payload or EOF' );
        ok( $error !~ /REPLY_SECRET|FROM_PORT|TO_PORT|PING/x, 'only a fixed diagnostic is returned' );
    }
    done_testing();
};

subtest 'one response per connection' => sub {
    plan skip_all => 'Linux fixture requires monotonic time and selectable pipes'
      unless $^O eq 'linux';
    my $deadline = Openi2pd::ProxyServiceProbe::now() + 10;
    my @tails = ( [ 'exact', '', '' ], [ 'coalesced extra', 'x', '' ], [ 'late extra', '', 'x' ] );
    for my $frame (
        [ 'fixed', { 'content-length' => '3' }, "ok\n", "ok\n" ],
        [ 'empty', { 'content-length' => '0' }, '', '' ],
        [ 'chunked', { 'transfer-encoding' => 'chunked' }, "3\r\nok\n\r\n0\r\n\r\n", "ok\n" ]
      )
    {
        my ( $name, $headers, $frame_bytes, $body ) = @{$frame};
        for my $extra (@tails) {
            my ( $kind, $buffered, $late ) = @{$extra};
            my $actual = Openi2pd::ProxyServiceProbe::read_http_body(
                proxy_tail($late), $deadline, $headers, $frame_bytes . $buffered );
            is( $actual, $buffered || $late ? undef : $body, "$name body with $kind input" );
        }
    }
    for my $extra (@tails) {
        my ( $kind, $buffered, $late ) = @{$extra};
        my $result = Openi2pd::ProxyServiceProbe::read_pong(
            proxy_tail($late), $deadline, "PONG test\n" . $buffered, 'test' );
        is( $result, $buffered || $late ? 'payload' : 'ok', "SOCKS and TCP with $kind input" );
    }
    is( Openi2pd::ProxyServiceProbe::read_pong( proxy_tail(''), $deadline, 'PONG test', 'test' ),
        'payload', 'partial line fails without retry' );
    my $short = Openi2pd::ProxyServiceProbe::read_http_body(
        proxy_tail(''), $deadline, { 'content-length' => '4' }, "ok\n" );
    ok( !defined $short, 'truncated HTTP response rejected at EOF' );
    my $chunk = Openi2pd::ProxyServiceProbe::read_http_body(
        proxy_tail( "100\r\n" . ( 'x' x 256 ) . "\r\n0\r\n\r\n" ),
        $deadline, { 'transfer-encoding' => 'chunked' }, '' );
    is( $chunk, 'x' x 256, 'chunk size line may share a read with a longer body' );
    my ( $status, $headers, $body ) = Openi2pd::ProxyServiceProbe::read_http_response(
        proxy_tail("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nok\nx"), $deadline );
    is( $status, 200, 'a malformed 200 retains its status to prevent retry' );
    ok( !defined $body, 'malformed 200 cannot establish a payload match' );
    for my $suffix (
        '', "\r\n", "\r\nMissing-Colon\r\n\r\n", "\r\nHeader: bad\x00value\r\n\r\n",
        "\r\nContent-Length: 3\r\nContent-Length: 3\r\n\r\nok\n",
        "\r\nTransfer-Encoding: chunked\r\nContent-Length: 0\r\n\r\n0\r\n\r\n"
      )
    {
        my ( $observed, undef, $response ) = Openi2pd::ProxyServiceProbe::read_http_response(
            proxy_tail( "HTTP/1.1 200 OK" . $suffix ), $deadline );
        is( $observed, 200, 'an observed success survives a malformed or incomplete header' );
        ok( !defined $response, 'an invalid success cannot establish payload delivery' );
    }
    my ( $valid_status, undef, $valid_body ) = Openi2pd::ProxyServiceProbe::read_http_response(
        proxy_tail("HTTP/1.1 200 OK\r\nContent-Length: 3 \t\r\n\r\nok\n"), $deadline );
    is( $valid_status, 200, 'valid coalesced HTTP response' );
    is( $valid_body, "ok\n", 'header parsing preserves initial body bytes' );
    my $success = "\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x01";
    for my $case (
        [ $success, 'ok' ],
        [ "\x05\x04", 'reply' ],
        [ "\x05\x00", 'payload' ],
        [ substr( $success, 0, -1 ), 'payload' ],
        [ substr( $success, 0, -1 ) . "\x02", 'payload' ],
        [ $success . 'x', 'payload' ]
      )
    {
        my ( $wire, $expected ) = @$case;
        my $result = Openi2pd::ProxyServiceProbe::socks_connect_reply(
            proxy_tail(''), \$wire, $deadline );
        is( $result, $expected, 'a malformed SOCKS success cannot be retried as a refusal' );
    }
    my $expired = Openi2pd::ProxyServiceProbe::now() - 1;
    my $wire = $success;
    isnt( Openi2pd::ProxyServiceProbe::socks_connect_reply( proxy_tail(''), \$wire, $expired ),
        'ok', 'preloaded data does not extend an expired SOCKS deadline' );
    isnt( Openi2pd::ProxyServiceProbe::read_pong( proxy_tail(''), $expired, "PONG test\n", 'test' ),
        'ok', 'preloaded data does not extend an expired TCP deadline' );
    done_testing();
};

sub read_report {
    my ( $dir, $file ) = @_;
    my $path = File::Spec->catfile( $dir, $file );
    open my $fh, '<:raw', $path or die "missing report $file\n";
    my $size = read $fh, my $body, 32_769;
    ( defined $size && $size <= 32_768 ) or die "invalid report size\n";
    close $fh or die "close report failed\n";
    return $body;
}

sub test_report_contracts {
    my ( $code, $out, $err );
    # Deliberately incomplete offline inputs. Preserve a genuine mismatch
    # even if later rows are missing. Never synthesize successful exchanges.
    my $report = File::Spec->catfile( 'reports', 'sam-report.pl' );
my $native = '6a67a2fbdb7d25f0aadf25b4a0f148be5dee5824';
my $java   = 'a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7';
my $header = "case\texpected\tjava\tnative\n";
my $broken = "MIN=3 MAX=3\t3.0\tINVALID\tINVALID\n";
for my $case (
    [ 'partial', $header . $broken, 1 ],
    [ 'untrusted', $header . "MIN=3 MAX=3\t3.0\tREPLY_SECRET\tINVALID\n", 0 ],
    [ 'overflow', $header . $broken . ( 'x' x 4097 ), 0 ],
    [ 'empty', '', 0 ]
  )
{
    my ( $name, $input, $failures ) = @{$case};
    my $source = fixture( "$name.tsv", $input );
    my $dir = File::Spec->catdir( $temporary, $name );
    ( $code, $out, $err ) = invoke(
        $report, $source, $dir, 0, $native, $java,
        'Linux', 'x86_64', 'clang++', 'OpenSSL-3', 1
    );
    is( $code, 2, "$name evidence overrides a zero probe status" );
    my $json = read_report( $dir, 'sam.json' );
    my $xml  = read_report( $dir, 'sam.xml' );
    my $md   = read_report( $dir, 'sam.md' );
    unlike( $json . $xml . $md . $out . $err,
        qr/ REPLY_SECRET | PASS /x, 'no untrusted text or false pass' );
    my $data = decode_json($json);
    is( $data->{result}, 'INFRASTRUCTURE_ERROR', 'incomplete evidence' );
    my @results = map { $_->{result} } @{ $data->{cases} };
    is( scalar @results, 8, 'all expected cases accounted for' );
    is( scalar( grep { $_ eq 'FAIL' } @results ),
        $failures, 'retains only observed mismatches' );
    my $errors = 8 - $failures;
    like( $xml, qr/ failures="$failures"\ errors="$errors" /x,
        'JUnit separates failures and missing evidence' );
    like( $md, qr/ INFRASTRUCTURE_ERROR /x, 'summary reports incomplete run' );
}
( $code, $out, $err ) = invoke( $stream, '--check-isolation' );
isnt( $code, 0, 'ordinary CTest has no designated interop namespace' );
is( $out, '', 'preflight alone publishes no stream evidence' );
like( $err, qr/namespace/x, 'isolation fails before any socket opens' );
for my $arguments (
    [],
    [ '--check-isolation', 28657, 28656 ],
    [ '--isolated-netid-42', 28656, 28657 ],
    [ '--isolated-netid-42', 28657, 28656, 'extra' ]
  )
{
    ( $code, $out, $err ) = invoke( $stream, @{$arguments} );
    isnt( $code, 0, 'stream driver refuses unapproved listener roles' );
    like( $err, qr/usage:\ sam-stream-exchange/x, 'rejected before opening any socket' );
    is( $out, '', 'no transfer evidence on usage error' );
}
my $stream_header = "case\tfrom_port\tto_port\tforward_bytes\treverse_bytes\tresult\n";
# Keep each full-length negative fixture wrong in exactly one field. An
# incomplete table would still be rejected if the field check disappeared.
my $stream_tail =
    "native-to-java\t31002\t41002\t66059\t66059\tPASS\n"
  . "java-to-java\t31003\t41003\t66059\t66059\tPASS\n"
  . "native-to-native\t31004\t41004\t66059\t66059\tPASS\n";
for my $case (
    [ 'partial-stream', "java-to-native\t31001\t41001\t66059\t66059\tPASS\n", 0 ],
    [ 'short-forward', "java-to-native\t31001\t41001\t66058\t66059\tPASS\n" . $stream_tail, 0 ],
    [ 'short-reverse', "java-to-native\t31001\t41001\t66059\t66058\tPASS\n" . $stream_tail, 0 ],
    [ 'wrong-route', "native-to-java\t31001\t41001\t66059\t66059\tPASS\n" . $stream_tail, 0 ],
    [ 'wrong-port', "java-to-native\t31001\t41002\t66059\t66059\tPASS\n" . $stream_tail, 0 ],
    [ 'untrusted-stream', "java-to-native\t31001\t41001\t66059\t66059\tREPLY_SECRET\n" . $stream_tail, 0 ],
    [ 'stream-timeout', '', 124 ],
    [ 'stream-signal', '', 143 ]
  )
{
    my ( $name, $rows, $status ) = @{$case};
    my $source = fixture( "$name.tsv", $status ? '' : $stream_header . $rows );
    my $dir = File::Spec->catdir( $temporary, $name );
    ( $code, $out, $err ) = invoke(
        $report, '--stream', $source, $dir, $status, $native, $java,
        'Linux', 'x86_64', 'clang++', 'OpenSSL-4', 9
    );
    is( $code, 2, "$name never establishes a stream pass" );
    my $json = read_report( $dir, 'sam.json' );
    my $xml = read_report( $dir, 'sam.xml' );
    my $md = read_report( $dir, 'sam.md' );
    unlike( $json . $xml . $md . $out . $err, qr/REPLY_SECRET|PASS/x, 'only confirmed counts can pass' );
    my $data = decode_json($json);
    is( $data->{scenario}, 'TEST-0439', 'stream evidence remains separate from HELLO' );
    is( $data->{probe_status}, $status, 'original stream probe status retained' );
    is( $data->{result}, $status == 124 ? 'TIMEOUT' : 'INFRASTRUCTURE_ERROR', 'stream evidence classified' );
    is( scalar @{ $data->{cases} }, 4, 'both mixed directions and both controls represented' );
    my $first = $data->{cases}[0];
    if ( $name eq 'partial-stream' ) {
        is( $first->{forward_bytes}, 66_059, 'complete row includes the binary CONNECT prefix' );
        is( $first->{reverse_bytes}, 66_059, 'complete row includes the binary ACCEPT prefix' );
    }
    else {
        ok( !exists $first->{forward_bytes} && !exists $first->{reverse_bytes},
            'no byte counts credited to an unconfirmed row' );
    }
    my $verdict = $status == 124 ? 'INCONCLUSIVE' : 'INFRASTRUCTURE_ERROR';
    is_deeply( [ map { $_->{result} } @{ $data->{cases} } ], [ ($verdict) x 4 ],
        'no individual route inherits a process timeout or a partial pass' );
    like( $xml, qr/tests="4"\ failures="0"\ errors="4"/x, 'all missing routes recorded as errors' );
    }
    return;
}

sub test_hello_exchange {
    my ( $code, $out, $err );
    my $hello = fixture( 'hello.txt', "HELLO VERSION MIN=3.0 MAX=3.3\n" );

for my $response (
    [ "HELLO REPLY RESULT=OK VERSION=3.3\n",          0 ],
    [ "HELLO REPLY RESULT=NOVERSION\n",               0 ],
    [ "HELLO REPLY RESULT=I2P_ERROR\n",               0 ],
    [ "HELLO REPLY RESULT=OK MESSAGE=REPLY_SECRET\n", 255 ]
  )
{
  SKIP: {
        skip 'fork-based local server requires POSIX', 4 if $^O eq 'MSWin32';
        my $listener = IO::Socket::INET->new(
            LocalAddr => '127.0.0.1',
            LocalPort => 0,
            Listen    => 1,
            Proto     => 'tcp'
        ) or die "create fixture listener failed\n";
        my $port = $listener->sockport;
        my $pid  = fork();
        defined $pid or die "fork fixture failed\n";
        if ( !$pid ) {
            local $SIG{ALRM} = sub { POSIX::_exit(91) };
            alarm 15;
            my $peer = $listener->accept or POSIX::_exit(92);
            my $line = <$peer>;
            POSIX::_exit(93)
              if !defined $line || $line ne "HELLO VERSION MIN=3.0 MAX=3.3\n";
            print {$peer} $response->[0] or POSIX::_exit(94);
            close $peer;
            POSIX::_exit(0);
        }
        close $listener;
        ( $code, $out, $err ) =
          invoke( 'sam-stream-send.pl', '127.0.0.1', $port, $hello );
        if ( $response->[1] == 255 ) {
            isnt( $code, 0, 'unexpected reply fields fail' );
            is( $out, '', 'unexpected reply is not published' );
        }
        else {
            is( $code, $response->[1],
                'valid exchange succeeds regardless of negotiation result' );
            is(
                $out,
                "$hello -> $response->[0]",
                'negotiated result remains observable'
            );
        }
        unlike(
            $out . $err,
            qr/ SECRET_SENTINEL | REPLY_SECRET /x,
            'no protocol data logged'
        );
        waitpid( $pid, 0 ) == $pid or die "wait for server failed\n";
        is( $?, 0, 'server observes exact request' );
    }
}
    return;
}

test_cli_contracts();
test_preflight_contracts();
test_proxy_contracts();
test_report_contracts();
test_hello_exchange();
done_testing();
