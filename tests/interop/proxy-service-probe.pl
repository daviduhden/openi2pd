#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: loopback-only I2PTunnel HTTP/SOCKS/TCP service probe.
#
# Every socket connects only to 127.0.0.1. Positive modes send a fixed
# token through a local HTTP proxy, SOCKS proxy or client tunnel and
# require the exact response body or line from a loopback backend.
# Negative modes send a loopback, private or documentation literal through
# a local proxy and require an explicit refusal. The unused local HTTP
# backend port must receive no connection. Output contains only allowlisted
# mode names and numeric status/reply codes.

package Openi2pd::ProxyServiceProbe;

use 5.016;
use strict;
use warnings;
use File::Basename qw(dirname);
use lib dirname(__FILE__) . '/lib';
use Openi2pd::InteropIsolation ();
use Errno qw(EAGAIN EWOULDBLOCK EINTR);
use IO::Select;
use IO::Socket::INET;
use Time::HiRes ();

my $http_token = qr/ [!#\$%&'*+.^_`|~0-9A-Za-z-]+ /x;

sub usage_fail {
    print STDERR
      "usage: proxy-service-probe.pl MODE ARGS\n",
      "  http-proxy 127.0.0.1 PROXY_PORT B32_HOST DEST_PORT TOKEN DEADLINE\n",
      "  socks 127.0.0.1 PROXY_PORT B32_HOST DEST_PORT TOKEN DEADLINE\n",
      "  tcp-tunnel 127.0.0.1 PORT TOKEN DEADLINE\n",
"  http-negative 127.0.0.1 PROXY_PORT TARGET_HOST TARGET_PORT DEADLINE SIDE\n",
"  socks-negative 127.0.0.1 PROXY_PORT TARGET_HOST TARGET_PORT DEADLINE SIDE\n",
      "  serve-http PORT TOKEN\n", "  serve-tcp PORT TOKEN\n"
      or exit 2;
    exit 2;
}

sub fail_probe {
    my ( $mode, $reason ) = @_;
    print STDERR "PROXY_PROBE_FAIL $mode $reason\n" or exit 1;
    exit 1;
}

sub ok_probe {
    my ($detail) = @_;
    print "PROXY_PROBE_OK $detail\n" or die "cannot write probe result\n";
    close STDOUT or die "cannot close probe result\n";
    exit 0;
}

sub valid_b32 {
    my ($value) = @_;
    return defined $value && $value =~ /\A [a-z2-7]{51} [aq] \. b32 \. i2p \z/x;
}

# Resolve the Linux clock only after argument and isolation checks. Other
# platforms still compile this file as part of the Perl inventory.
sub now {
    return Time::HiRes::clock_gettime( Time::HiRes::CLOCK_MONOTONIC() );
}

sub remaining {
    my ($deadline) = @_;
    my $seconds_left = $deadline - now();
    return $seconds_left > 0 ? $seconds_left : 0;
}

sub nap_short {
    my ($deadline) = @_;
    my $seconds_left = remaining($deadline);
    return if $seconds_left <= 0;
    Time::HiRes::sleep( $seconds_left > 0.5 ? 0.5 : $seconds_left );
    return;
}

sub connect_loopback {
    my ( $port, $deadline ) = @_;
    my $seconds_left = remaining($deadline);
    return if $seconds_left <= 0;
    my $timeout = $seconds_left > 2 ? 2 : $seconds_left;
    my $sock    = IO::Socket::INET->new(
        PeerAddr => '127.0.0.1',
        PeerPort => $port,
        Proto    => 'tcp',
        Timeout  => $timeout
    );
    return if !defined $sock || remaining($deadline) <= 0;
    $sock->blocking(0);
    return $sock;
}

# Return 1 after new bytes, 0 on a short wait, -1 on EOF, -2 on timeout or
# I/O failure, and -3 when the bounded buffer would exceed its limit.
sub fill_buffer {
    my ( $sock, $buffer_ref, $deadline, $limit ) = @_;
    my $space = $limit - length($$buffer_ref);
    return -3 if $space < 0;
    my $seconds_left = remaining($deadline);
    return -2 if $seconds_left <= 0;
    my $wait   = $seconds_left > 0.25 ? 0.25 : $seconds_left;
    my $select = IO::Select->new($sock);
    my @ready  = $select->can_read($wait);
    return 0 unless @ready;
    return -2 if remaining($deadline) <= 0;
    my $chunk = '';
    # A short framing line may share a read with the next body. Fill only
    # the current buffer, then probe one byte if the caller needs EOF.
    my $count = sysread( $sock, $chunk, $space < 4096 ? ( $space || 1 ) : 4096 );

    if ( !defined $count ) {
        return 0 if $! == EAGAIN || $! == EWOULDBLOCK || $! == EINTR;
        return -2;
    }
    return -2 if remaining($deadline) <= 0;
    return -1 if $count == 0;
    return -3 if $count > $space;
    $$buffer_ref .= $chunk;
    return 1;
}

sub read_to_eof {
    my ( $sock, $deadline, $buffer, $limit ) = @_;
    my $state = 0;
    while ( $state >= 0 ) {
        $state = fill_buffer( $sock, \$buffer, $deadline, $limit );
    }
    return $buffer if $state == -1;
    return;
}

sub write_all {
    my ( $sock, $data, $deadline ) = @_;
    my $offset = 0;
    my $length = length($data);
    while ( $offset < $length ) {
        my $seconds_left = remaining($deadline);
        return 0 if $seconds_left <= 0;
        my $wait   = $seconds_left > 0.25 ? 0.25 : $seconds_left;
        my $select = IO::Select->new($sock);
        my @ready  = $select->can_write($wait);
        next unless @ready;
        return 0 if remaining($deadline) <= 0;
        my $count = syswrite( $sock, $data, $length - $offset, $offset );
        if ( !defined $count ) {
            next if $! == EAGAIN || $! == EWOULDBLOCK || $! == EINTR;
            return 0;
        }
        return 0 if $count <= 0 || remaining($deadline) <= 0;
        $offset += $count;
    }
    return 1;
}

sub read_exact_buf {
    my ( $sock, $buffer_ref, $need, $deadline, $limit ) = @_;
    $limit = 65536 unless defined $limit;
    while ( length($$buffer_ref) < $need ) {
        my $state = fill_buffer( $sock, $buffer_ref, $deadline, $limit );
        return if $state < 0;
    }
    return if remaining($deadline) <= 0;
    return substr( $$buffer_ref, 0, $need, '' );
}

sub read_until_marker {
    my ( $sock, $marker, $deadline, $limit ) = @_;
    my $buffer = '';
    while (1) {
        my $index = index( $buffer, $marker );
        if ( $index >= 0 ) {
            my $end  = $index + length($marker);
            my $head = substr( $buffer, 0, $end );
            my $rest = substr( $buffer, $end );
            return ( $head, $rest );
        }
        return ( undef, undef ) if length($buffer) > $limit;
        my $state = fill_buffer( $sock, \$buffer, $deadline, $limit );
        return ( undef, undef ) if $state < 0;
    }
    return;
}

sub read_line_buf {
    my ( $sock, $buffer_ref, $deadline, $limit ) = @_;
    while (1) {
        return if remaining($deadline) <= 0;
        my $index = index( $$buffer_ref, "\n" );
        return if $index >= $limit;
        return substr( $$buffer_ref, 0, $index + 1, '' ) if $index >= 0;
        return if length($$buffer_ref) > $limit;
        my $state = fill_buffer( $sock, $buffer_ref, $deadline, $limit );
        return if $state < 0;
    }
    return;
}

sub read_http_headers {
    my ( $sock, $deadline ) = @_;
    my $budget = 65_536;
    my $rest = '';
    my $status_line = read_line_buf( $sock, \$rest, $deadline, $budget );
    my $status_prefix = qr/\A HTTP\/1\.[01] \x20 ([0-9]{3}) (?= [ \r\n] | \z )/x;
    my $status_tail = qr/\A (?:\x20 [^\x00-\x08\x0a-\x1f\x7f]*)? \r\n \z/x;
    # Keep an observed 200 even if the remaining header is truncated.
    my ($status) = ( $status_line // $rest ) =~ $status_prefix;
    return ( undef, undef, undef ) unless defined $status;
    $status = int $status;
    return ( $status, undef, undef )
      unless defined $status_line
      && $status_line =~ $status_prefix
      && substr( $status_line, 12 ) =~ $status_tail;
    $budget -= length $status_line;
    my %headers;
    while ( $budget >= 2 ) {
        my $line = read_line_buf( $sock, \$rest, $deadline, $budget );
        return ( $status, undef, undef ) unless defined $line;
        $budget -= length $line;
        return ( $status, \%headers, $rest ) if $line eq "\r\n";
        return ( $status, undef, undef )
          unless $line =~ /\A ($http_token) : [ \t]* ([^\x00-\x08\x0a-\x1f\x7f]*) \r\n \z/x;
        my ( $name, $value ) = ( $1, $2 );
        $value =~ s/[ \t]+ \z//x;
        $name = lc $name;
        if ( exists $headers{$name} ) {
            $headers{$name} .= ',' . $value;
        }
        else {
            $headers{$name} = $value;
        }
    }
    return ( $status, undef, undef );
}

sub read_http_response {
    my ( $sock, $deadline ) = @_;
    my ( $status, $fields, $rest ) = read_http_headers( $sock, $deadline );
    return ( $status, undef, undef ) unless defined $fields;
    # Preserve the status on framing errors. A corrupt 200 response is a
    # payload failure and must not be hidden by retrying the request.
    my $body = read_http_body( $sock, $deadline, $fields, $rest );
    return ( $status, $fields, $body );
}

sub read_http_body {
    my ( $sock, $deadline, $fields, $buffer ) = @_;
    my $encoding = $fields->{'transfer-encoding'};
    my $length   = $fields->{'content-length'};
    if ( defined $encoding ) {
        return if defined $length || lc($encoding) ne 'chunked';
        return read_chunked_body( $sock, $deadline, $buffer );
    }
    return read_to_eof( $sock, $deadline, $buffer, 65536 ) unless defined $length;
    return if $length !~ /\A [0-9]{1,6} \z/x || $length > 65536;
    # The fixture requests Connection: close. Read through EOF even when
    # all declared bytes arrived with the headers.
    my $body = read_to_eof( $sock, $deadline, $buffer, int($length) );
    return unless defined $body && length($body) == $length;
    return $body;
}

sub read_chunked_body {
    my ( $sock, $deadline, $buffer ) = @_;
    my $body = '';
    while (1) {
        my $line = read_line_buf( $sock, \$buffer, $deadline, 128 );
        return unless defined $line;
        return unless $line =~ /\A ([0-9A-Fa-f]{1,8}) \r\n \z/x;
        my $size = hex $1;
        return if length($body) + $size > 65536;
        last   if $size == 0;
        my $chunk = read_exact_buf( $sock, \$buffer, $size, $deadline, 65536 );
        return unless defined $chunk;
        my $end = read_exact_buf( $sock, \$buffer, 2, $deadline, 65536 );
        return unless defined $end && $end eq "\r\n";
        $body .= $chunk;
    }
    # The synthetic servers never send trailer fields.
    my $trailer = read_exact_buf( $sock, \$buffer, 2, $deadline, 1024 );
    return unless defined $trailer && $trailer eq "\r\n";
    return unless defined read_to_eof( $sock, $deadline, $buffer, 0 );
    return $body;
}

sub attempt_http_proxy {
    my ( $proxy_port, $dest_host, $dest_port, $token, $deadline ) = @_;
    my $sock = connect_loopback( $proxy_port, $deadline );
    return 'connect' unless defined $sock;
    my $request =
        "GET http://$dest_host:$dest_port/$token HTTP/1.1\r\n"
      . "Host: $dest_host:$dest_port\r\n"
      . "Connection: close\r\n"
      . "User-Agent: openi2pd-interop-probe/1\r\n\r\n";
    my $written = write_all( $sock, $request, $deadline );
    my ( $status, $headers, $body ) =
      $written
      ? read_http_response( $sock, $deadline )
      : ( undef, undef, undef );
    close $sock or return 'close';
    return 'write'    unless $written;
    return 'response' unless defined $status;
    return 'status'   unless $status == 200;
    return 'payload-missing' unless defined $body;
    return 'payload-mismatch' unless $body eq "$token\n";
    return 'ok';
}

sub probe_http_proxy {
    my ( $proxy_port, $dest_host, $dest_port, $token, $seconds ) = @_;
    my $deadline       = now() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_http_proxy( $proxy_port, $dest_host, $dest_port, $token,
            $deadline );
        ok_probe('http-proxy') if $result eq 'ok';
        fail_probe( 'http-proxy', $result )
          if $result eq 'payload-missing' || $result eq 'payload-mismatch';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'http-proxy', $failure_reason );
    return;
}

sub attempt_http_negative {
    my ( $proxy_port, $target_host, $target_port, $deadline ) = @_;
    my $sock = connect_loopback( $proxy_port, $deadline );
    return 'connect' unless defined $sock;
    my $request =
        "GET http://$target_host:$target_port/ HTTP/1.1\r\n"
      . "Host: $target_host:$target_port\r\n"
      . "Connection: close\r\n"
      . "User-Agent: openi2pd-interop-probe/1\r\n\r\n";
    my $written = write_all( $sock, $request, $deadline );
    my ( $status, $headers, $body ) =
      $written
      ? read_http_response( $sock, $deadline )
      : ( undef, undef, undef );
    close $sock or return 'close';
    return 'write'    unless $written;
    return 'response' unless defined $status && defined $body;
    return "ok:$status" if $status >= 400 && $status <= 599;
    return 'unexpected';
}

sub probe_http_negative {
    my ( $proxy_port, $target_host, $target_port, $seconds, $side ) = @_;
    my $result = attempt_http_negative( $proxy_port, $target_host, $target_port, now() + $seconds );
    my $expected = $target_host eq '192.0.2.1' ? ( $side eq 'java' ? 503 : 502 ) : 403;
    fail_probe( 'http-negative', 'status' ) unless $result eq "ok:$expected";
    return "http-negative status=$expected";
}

sub socks_greeting {
    my ( $sock, $deadline ) = @_;
    return 0 unless write_all( $sock, "\x05\x01\x00", $deadline );
    my $buffer = '';
    my $reply  = read_exact_buf( $sock, \$buffer, 2, $deadline, 512 );
    return defined $reply && $reply eq "\x05\x00" && !length $buffer;
}

sub socks_request_bytes {
    my ( $dest_host, $dest_port ) = @_;
    if ( valid_b32($dest_host) ) {
        return
            "\x05\x01\x00\x03"
          . pack( 'C', length($dest_host) )
          . $dest_host
          . pack( 'n', $dest_port );
    }
    my @octets = $dest_host =~ /\A
        ([0-9]{1,3}) \. ([0-9]{1,3}) \. ([0-9]{1,3}) \. ([0-9]{1,3})
        \z/x;
    return unless @octets == 4;
    return "\x05\x01\x00\x01" . pack( 'C4', @octets ) . pack( 'n', $dest_port );
}

sub read_pong {
    my ( $sock, $deadline, $buffer, $token ) = @_;
    my $line = read_line_buf( $sock, \$buffer, $deadline, 512 );
    # A tunnel may close before it has a route. Once data arrives, an
    # incomplete line is evidence of a bad payload.
    return 'payload' if !defined $line && length $buffer;
    return 'response' unless defined $line;
    return 'payload' unless $line eq "PONG $token\n"
      && defined read_to_eof( $sock, $deadline, $buffer, 0 );
    return 'ok';
}

sub socks_connect_reply {
    my ( $sock, $buffer_ref, $deadline ) = @_;
    # Java confirmConnection() and native SOCKS5ConnectSuccessReply()
    # both return the literal IPv4 endpoint 127.0.0.1:1.
    my $reply = read_exact_buf( $sock, $buffer_ref, 10, $deadline, 512 );
    return 'ok' if defined $reply && $reply eq "\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x01"
      && !length $$buffer_ref;
    # Retry a temporary refusal while tunnels are building. A partial
    # success remains in the buffer if the peer closed before byte ten.
    return 'payload' if substr( $reply // $$buffer_ref, 0, 2 ) eq "\x05\x00";
    return 'reply';
}

sub attempt_socks_positive {
    my ( $proxy_port, $dest_host, $dest_port, $token, $deadline ) = @_;
    my $sock = connect_loopback( $proxy_port, $deadline );
    return 'connect' unless defined $sock;
    if ( !socks_greeting( $sock, $deadline ) ) {
        close $sock or return 'close';
        return 'greeting';
    }
    my $request = socks_request_bytes( $dest_host, $dest_port );
    if ( !defined $request || !write_all( $sock, $request, $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $buffer = '';
    my $reply = socks_connect_reply( $sock, \$buffer, $deadline );
    if ( $reply ne 'ok' ) {
        close $sock or return 'close';
        return $reply;
    }
    if ( !write_all( $sock, "PING $token\n", $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $result = read_pong( $sock, $deadline, $buffer, $token );
    close $sock or return 'close';
    return $result;
}

sub probe_socks_positive {
    my ( $proxy_port, $dest_host, $dest_port, $token, $seconds ) = @_;
    my $deadline       = now() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_socks_positive( $proxy_port, $dest_host, $dest_port, $token,
            $deadline );
        ok_probe('socks') if $result eq 'ok';
        fail_probe( 'socks', 'payload' ) if $result eq 'payload';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'socks', $failure_reason );
    return;
}

sub socks_refusal {
    my ( $code, $host, $port ) = @_;
    return pack( 'C5', 5, $code, 0, 3, length $host ) . $host . pack( 'n', $port );
}

sub attempt_socks_negative {
    my ( $proxy_port, $target_host, $target_port, $deadline, $expected ) = @_;
    my $sock = connect_loopback( $proxy_port, $deadline );
    return 'connect' unless defined $sock;
    if ( !socks_greeting( $sock, $deadline ) ) {
        close $sock or return 'close';
        return 'greeting';
    }
    my $request = socks_request_bytes( $target_host, $target_port );
    if ( !defined $request || !write_all( $sock, $request, $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $reply = read_to_eof( $sock, $deadline, '', length $expected );
    close $sock or return 'close';
    return 'reply' unless defined $reply && $reply eq $expected;
    return 'ok';
}

sub expected_socks_refusal {
    my ( $target_host, $target_port, $side ) = @_;
    # Java 2.14.1 SOCKS5Server sends REP 2 and throws SOCKSException.
    # Its IOException handler then sends REP 4. Only 127.0.0.1 takes its
    # localhost branch here. Both other targets have no configured outproxy.
    if ( $side eq 'java' ) {
        my $wire = socks_refusal( 2, '0.0.0.0', 0 ) . socks_refusal( 4, '0.0.0.0', 0 );
        return ( $wire, 'socks-negative reply=2,4' );
    }
    # Native sends a single reply with the original target.
    my $code = $target_host eq '192.0.2.1' ? 8 : 2;
    return ( socks_refusal( $code, $target_host, $target_port ), "socks-negative reply=$code" );
}

sub probe_socks_negative {
    my ( $proxy_port, $target_host, $target_port, $seconds, $side ) = @_;
    my ( $expected, $detail ) = expected_socks_refusal( $target_host, $target_port, $side );
    my $result = attempt_socks_negative( $proxy_port, $target_host, $target_port,
        now() + $seconds, $expected );
    fail_probe( 'socks-negative', $result ) unless $result eq 'ok';
    return $detail;
}

sub attempt_tcp_tunnel {
    my ( $port, $token, $deadline ) = @_;
    my $sock = connect_loopback( $port, $deadline );
    return 'connect' unless defined $sock;
    if ( !write_all( $sock, "PING $token\n", $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $result = read_pong( $sock, $deadline, '', $token );
    close $sock or return 'close';
    return $result;
}

sub probe_tcp_tunnel {
    my ( $port, $token, $seconds ) = @_;
    my $deadline       = now() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result = attempt_tcp_tunnel( $port, $token, $deadline );
        ok_probe('tcp-tunnel') if $result eq 'ok';
        fail_probe( 'tcp-tunnel', 'payload' ) if $result eq 'payload';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'tcp-tunnel', $failure_reason );
    return;
}

sub handle_http_backend {
    my ( $client, $token ) = @_;
    $client->blocking(0);
    my $deadline = now() + 10;
    my ( $header, $rest ) =
      read_until_marker( $client, "\r\n\r\n", $deadline, 8192 );
    return if !defined $header || length $rest;
    my ($request_line) = split / \r\n /x, $header, 2;
    return unless defined $request_line;
    my ( $method, $target, $version ) = split /\x20/x, $request_line, 3;
    return
         unless defined $version
      && $method eq 'GET'
      && $target eq "/$token"
      && $version =~ /\A HTTP\/1\.[01] \z/x;
    my $body = "$token\n";
    my $response =
        "HTTP/1.1 200 OK\r\n"
      . "Content-Type: text/plain\r\n"
      . "Content-Length: "
      . length($body) . "\r\n"
      . "Cache-Control: no-store\r\n"
      . "Connection: close\r\n\r\n"
      . $body;
    return write_all( $client, $response, $deadline );
}

sub serve_backend {
    my ( $mode, $port, $token, $handler ) = @_;
    my $listener = IO::Socket::INET->new(
        LocalAddr => '127.0.0.1',
        LocalPort => $port,
        Proto     => 'tcp',
        Listen    => 16,
        ReuseAddr => 1
    ) or fail_probe( $mode, 'bind' );
    local $| = 1;
    print "PROXY_PROBE_SERVER $mode\n" or fail_probe( $mode, 'write' );
    while (1) {
        my $client = $listener->accept();
        next if !defined $client && $! == EINTR;
        fail_probe( $mode, 'accept' ) unless defined $client;
        $handler->( $client, $token );
        close $client or fail_probe( $mode, 'close' );
    }
    return;
}

sub handle_tcp_backend {
    my ( $client, $token ) = @_;
    $client->blocking(0);
    my $deadline = now() + 10;
    my $buffer   = '';
    my $line     = read_line_buf( $client, \$buffer, $deadline, 512 );
    return if !defined $line || $line ne "PING $token\n" || length $buffer;
    return write_all( $client, "PONG $token\n", $deadline );
}

sub run_service {
    my ( $mode, @args ) = @_;
    @args == 2 or usage_fail();
    my ( $port, $token ) = @args;
    if ( $mode eq 'serve-http' ) {
        usage_fail() unless $port eq '28801' && $token eq 'openi2pd-native-http-ok';
        Openi2pd::InteropIsolation::require_private_network();
        return serve_backend( $mode, $port, $token, \&handle_http_backend );
    }
    usage_fail() unless $port eq '28802' && $token eq 'openi2pd-native-tcp-ok';
    Openi2pd::InteropIsolation::require_private_network();
    return serve_backend( $mode, $port, $token, \&handle_tcp_backend );
}

# A loopback address by itself does not identify a proxy or a backend.
# Bind each client port to one protocol and the opposite service's token.
my %listeners = (
    28711 => [ 'java',   'http-proxy', 'openi2pd-native-http-ok' ],
    28712 => [ 'java',   'socks',      'openi2pd-native-tcp-ok' ],
    28713 => [ 'java',   'tcp-tunnel', 'openi2pd-native-tcp-ok' ],
    28811 => [ 'native', 'http-proxy', 'openi2pd-java-http-ok' ],
    28812 => [ 'native', 'socks',      'openi2pd-java-tcp-ok' ],
    28813 => [ 'native', 'tcp-tunnel', 'openi2pd-java-tcp-ok' ],
);

sub run_positive {
    my ( $mode, @args ) = @_;
    @args == 6 or usage_fail();
    my ( $proxy_host, $proxy_port, $dest_host, $dest_port, $token, $seconds ) =
      @args;
    my $listener = $listeners{$proxy_port};
    usage_fail()
      unless $proxy_host eq '127.0.0.1'
      && $listener && $listener->[1] eq $mode
      && valid_b32($dest_host)
      && $dest_port eq ( $mode eq 'http-proxy' ? '8080' : '9090' )
      && $token eq $listener->[2] && $seconds eq '150';
    Openi2pd::InteropIsolation::require_private_network();
    my $probe = $mode eq 'http-proxy' ? \&probe_http_proxy : \&probe_socks_positive;
    return $probe->( $proxy_port, $dest_host, $dest_port, $token, $seconds );
}

sub run_tunnel {
    my ( $mode, @args ) = @_;
    @args == 4 or usage_fail();
    my ( $local_host, $port, $token, $seconds ) = @args;
    my $listener = $listeners{$port};
    usage_fail()
      unless $local_host eq '127.0.0.1'
      && $listener && $listener->[1] eq $mode
      && $token eq $listener->[2] && $seconds eq '150';
    Openi2pd::InteropIsolation::require_private_network();
    return probe_tcp_tunnel( $port, $token, $seconds );
}

sub valid_negative_target {
    my ( $host, $port, $side ) = @_;
    return $port eq ( $side eq 'native' ? '28801' : '28701' ) if $host eq '127.0.0.1';
    return $port eq '80' && ( $host eq '10.0.0.1' || $host eq '192.0.2.1' );
}

sub run_negative {
    my ( $mode, @args ) = @_;
    @args == 6 or usage_fail();
    my ( $proxy_host, $proxy_port, $target_host, $target_port, $seconds, $side )
      = @args;
    my $listener = $listeners{$proxy_port};
    usage_fail()
      unless $proxy_host eq '127.0.0.1'
      && $listener && $listener->[0] eq $side
      && $listener->[1] eq ( $mode eq 'http-negative' ? 'http-proxy' : 'socks' )
      && $seconds eq '30'
      && valid_negative_target( $target_host, $target_port, $side );
    Openi2pd::InteropIsolation::require_private_network();

    # Only the opposite side has a running backend. Reserve this side's
    # unused port and fail if a connection was queued before the refusal.
    my $guard;
    if ( $target_host eq '127.0.0.1' ) {
        $guard = IO::Socket::INET->new(
            LocalAddr => '127.0.0.1', LocalPort => $target_port,
            Proto => 'tcp', Listen => 1, ReuseAddr => 1
        ) or fail_probe( $mode, 'guard-bind' );
    }
    my $probe = $mode eq 'http-negative' ? \&probe_http_negative : \&probe_socks_negative;
    my $detail = $probe->( $proxy_port, $target_host, $target_port, $seconds, $side );
    if ($guard) {
        my $select = IO::Select->new($guard);
        local $! = 0;
        my @ready = $select->can_read(0);
        fail_probe( $mode, 'guard-connection' ) if @ready || $!;
        close $guard or fail_probe( $mode, 'guard-close' );
    }
    ok_probe($detail);
    return;
}

my %dispatch = (
    'serve-http'    => \&run_service,
    'serve-tcp'     => \&run_service,
    'http-proxy'    => \&run_positive,
    'socks'         => \&run_positive,
    'tcp-tunnel'    => \&run_tunnel,
    'http-negative' => \&run_negative,
    'socks-negative' => \&run_negative,
);
unless (caller) {
    local $SIG{PIPE} = 'IGNORE';
    @ARGV >= 2 or usage_fail();
    my $mode = shift @ARGV;
    exists $dispatch{$mode} or usage_fail();
    $dispatch{$mode}->( $mode, @ARGV );
    fail_probe( $mode, 'missing-result' );
}

1;

__END__

=head1 NAME

proxy-service-probe.pl - bounded HTTP, SOCKS and TCP mixed-router probes

=head1 CONTRACT

Only the assigned loopback listener, destination port, backend token and
deadline for each role are accepted. Check the isolated network before
opening sockets. The fixture sends one request per connection. Require
EOF after the HTTP body, TCP line or complete SOCKS refusal sequence.

Usage errors exit 2 and explicit probe failures exit 1. Isolation and
I/O errors also terminate with a nonzero status.
Only a completed probe prints C<PROXY_PROBE_OK> and exits zero. Loading
the file for parser tests neither opens sockets nor emits observations.

=cut
