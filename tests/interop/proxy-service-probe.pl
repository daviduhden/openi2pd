#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: loopback-only I2PTunnel HTTP/SOCKS/TCP service probe.
#
# Every socket connects only to 127.0.0.1. Positive modes send a fixed
# token through a local HTTP proxy, SOCKS proxy or client tunnel and
# require the exact response body or line from a loopback backend.
# Negative modes send a loopback or documentation clearnet literal through
# a local proxy and require an explicit refusal. Output contains only
# allowlisted mode names, numeric status/reply codes and fixed tokens.

use 5.016;
use strict;
use warnings;
use Errno qw(EAGAIN EWOULDBLOCK EINTR);
use IO::Select;
use IO::Socket::INET;
use Time::HiRes qw(time);

local $SIG{PIPE} = 'IGNORE';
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
    exit 0;
}

sub valid_port {
    my ($value) = @_;
    return
         defined $value
      && $value =~ /\A [0-9]{1,5} \z/x
      && $value >= 1
      && $value <= 65535;
}

sub valid_deadline {
    my ($value) = @_;
    return
         defined $value
      && $value =~ /\A [0-9]{1,3} \z/x
      && $value >= 1
      && $value <= 300;
}

sub valid_token {
    my ($value) = @_;
    return defined $value && $value =~ /\A [A-Za-z0-9._-]{1,64} \z/x;
}

sub valid_b32 {
    my ($value) = @_;
    return defined $value && $value =~ /\A [a-z2-7]{52} \. b32 \. i2p \z/x;
}

sub valid_negative_target {
    my ($host) = @_;
    return 0 if !defined $host || length($host) > 64;
    return 1 if $host eq 'localhost';
    my @octets = $host =~ /\A
        ([0-9]{1,3}) \. ([0-9]{1,3}) \. ([0-9]{1,3}) \. ([0-9]{1,3})
        \z/x;
    return 0 unless @octets == 4;
    for my $octet (@octets) {
        return 0 if $octet > 255;
    }
    return allowed_negative_network(@octets);
}

sub allowed_negative_network {
    my @octets = @_;
    return 1 if $octets[0] == 127 || $octets[0] == 10;
    return 1 if $octets[0] == 172 && $octets[1] >= 16 && $octets[1] <= 31;
    return 1 if $octets[0] == 192 && $octets[1] == 168;
    return 1 if $octets[0] == 169 && $octets[1] == 254;
    return 1 if $octets[0] == 192 && $octets[1] == 0  && $octets[2] == 2;
    return 1 if $octets[0] == 198 && $octets[1] == 51 && $octets[2] == 100;
    return 1 if $octets[0] == 203 && $octets[1] == 0  && $octets[2] == 113;
    return 0;
}

sub remaining {
    my ($deadline) = @_;
    my $seconds_left = $deadline - time();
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
    my $timeout = $seconds_left > 2 ? 2 : 1;
    my $sock    = IO::Socket::INET->new(
        PeerAddr => '127.0.0.1',
        PeerPort => $port,
        Proto    => 'tcp',
        Timeout  => $timeout
    );
    return unless defined $sock;
    $sock->blocking(0);
    return $sock;
}

# Return 1 after new bytes, 0 on a short wait, -1 on EOF, -2 on timeout or
# I/O failure, and -3 when the bounded buffer would exceed its limit.
sub fill_buffer {
    my ( $sock, $buffer_ref, $deadline, $limit ) = @_;
    my $seconds_left = remaining($deadline);
    return -2 if $seconds_left <= 0;
    my $wait   = $seconds_left > 0.25 ? 0.25 : $seconds_left;
    my $select = IO::Select->new($sock);
    my @ready  = $select->can_read($wait);
    return 0 unless @ready;
    my $chunk = '';
    my $count = sysread( $sock, $chunk, 4096 );

    if ( !defined $count ) {
        return 0 if $! == EAGAIN || $! == EWOULDBLOCK || $! == EINTR;
        return -2;
    }
    return -1 if $count == 0;
    $$buffer_ref .= $chunk;
    return -3 if length($$buffer_ref) > $limit;
    return 1;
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
        my $count = syswrite( $sock, $data, $length - $offset, $offset );
        if ( !defined $count ) {
            next if $! == EAGAIN || $! == EWOULDBLOCK || $! == EINTR;
            return 0;
        }
        return 0 if $count <= 0;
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
        my $index = index( $$buffer_ref, "\n" );
        return substr( $$buffer_ref, 0, $index + 1, '' ) if $index >= 0;
        return if length($$buffer_ref) > $limit;
        my $state = fill_buffer( $sock, $buffer_ref, $deadline, $limit );
        return if $state < 0;
    }
    return;
}

sub read_http_headers {
    my ( $sock, $deadline ) = @_;
    my ( $header, $rest ) =
      read_until_marker( $sock, "\r\n\r\n", $deadline, 65536 );
    return ( undef, undef ) unless defined $header;
    my @lines       = split / \r\n /x, $header;
    my $status_line = shift @lines;
    return ( undef, undef )
      unless defined $status_line
      && $status_line =~ /\A HTTP\/1\.[01] \x20 ([0-9]{3}) (?: \x20 .* )? \z/x;
    my $status = int($1);
    my %headers;

    for my $line (@lines) {
        next if $line eq '';
        return ( undef, undef )
          unless $line =~ /\A ($http_token) : [ \t]* (.*?) [ \t]* \z/x;
        my ( $name, $value ) = ( $1, $2 );
        $name = lc $name;
        if ( exists $headers{$name} ) {
            $headers{$name} .= ',' . $value;
        }
        else {
            $headers{$name} = $value;
        }
    }
    return ( $status, \%headers, $rest );
}

sub read_http_response {
    my ( $sock, $deadline ) = @_;
    my ( $status, $fields, $rest ) = read_http_headers( $sock, $deadline );
    return ( undef, undef ) unless defined $status;
    my $body     = '';
    my $encoding = $fields->{'transfer-encoding'} // '';
    my $length   = $fields->{'content-length'};
    if ( $encoding =~ / (?: ^ | , ) \s* chunked \b /ix ) {
        $body = read_chunked_body( $sock, $deadline, $rest // '' );
        return ( undef, undef ) unless defined $body;
    }
    elsif ( defined $length ) {
        return ( undef, undef )
          if $length !~ /\A [0-9]{1,6} \z/x || $length > 65536;
        my $buffer = $rest // '';
        if ( $length > 0 ) {
            $body =
              read_exact_buf( $sock, \$buffer, int($length), $deadline, 65536 );
            return ( undef, undef ) unless defined $body;
        }
    }
    else {
        my $buffer = $rest // '';
        while (1) {
            my $state = fill_buffer( $sock, \$buffer, $deadline, 65536 );
            last                    if $state == -1;
            return ( undef, undef ) if $state < 0;
        }
        $body = $buffer;
    }
    return ( $status, $fields, $body );
}

sub read_chunked_body {
    my ( $sock, $deadline, $buffer ) = @_;
    my $body = '';
    while (1) {
        my $line = read_line_buf( $sock, \$buffer, $deadline, 128 );
        return unless defined $line;
        $line               =~ s/ \r? \n \z //x;
        $line               =~ s/ ; .* \z //x;
        return unless $line =~ /\A [0-9A-Fa-f]{1,8} \z/x;
        my $size = hex $line;
        return if length($body) + $size > 65536;
        last   if $size == 0;
        my $chunk = read_exact_buf( $sock, \$buffer, $size, $deadline, 65536 );
        return unless defined $chunk;
        my $end = read_exact_buf( $sock, \$buffer, 2, $deadline, 65536 );
        return unless defined $end && $end eq "\r\n";
        $body .= $chunk;
    }
    while (1) {
        my $trailer = read_line_buf( $sock, \$buffer, $deadline, 1024 );
        return unless defined $trailer;
        last if $trailer eq "\r\n" || $trailer eq "\n";
    }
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
    return 'payload'
      unless defined $body && $body eq "$token\n";
    return 'ok';
}

sub probe_http_proxy {
    my ( $proxy_port, $dest_host, $dest_port, $token, $seconds ) = @_;
    my $deadline       = time() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_http_proxy( $proxy_port, $dest_host, $dest_port, $token,
            $deadline );
        ok_probe('http-proxy') if $result eq 'ok';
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
    return 'response' unless defined $status;
    return "ok:$status" if $status >= 400 && $status <= 599;
    return 'unexpected';
}

sub probe_http_negative {
    my ( $proxy_port, $target_host, $target_port, $seconds, $side ) = @_;
    my $deadline       = time() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_http_negative( $proxy_port, $target_host, $target_port,
            $deadline );
        if ( $result =~ /\A ok: ([0-9]{3}) \z/x ) {
            my $expected =
              $target_host eq "192.0.2.1"
              ? ( $side eq "java" ? 503 : 502 )
              : 403;
            fail_probe( "http-negative", "status" ) unless $1 == $expected;
            ok_probe("http-negative status=$1");
        }
        fail_probe( 'http-negative', 'status' ) if $result eq 'unexpected';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'http-negative', $failure_reason );
    return;
}

sub socks_greeting {
    my ( $sock, $deadline ) = @_;
    return 0 unless write_all( $sock, "\x05\x01\x00", $deadline );
    my $buffer = '';
    my $reply  = read_exact_buf( $sock, \$buffer, 2, $deadline, 512 );
    return defined $reply && $reply eq "\x05\x00";
}

sub read_socks_reply {
    my ( $sock, $deadline ) = @_;
    my $buffer = '';
    my $head   = read_exact_buf( $sock, \$buffer, 4, $deadline, 8192 );
    return
         unless defined $head
      && substr( $head, 0, 1 ) eq "\x05"
      && substr( $head, 2, 1 ) eq "\x00";
    my $status = ord substr( $head, 1, 1 );
    my $type   = ord substr( $head, 3, 1 );
    if ( $type == 1 ) {
        my $tail = read_exact_buf( $sock, \$buffer, 6, $deadline, 8192 );
        return unless defined $tail;
    }
    elsif ( $type == 3 ) {
        my $len = read_exact_buf( $sock, \$buffer, 1, $deadline, 8192 );
        return unless defined $len;
        my $size = ord $len;
        my $tail =
          read_exact_buf( $sock, \$buffer, $size + 2, $deadline, 8192 );
        return unless defined $tail;
    }
    elsif ( $type == 4 ) {
        my $tail = read_exact_buf( $sock, \$buffer, 18, $deadline, 8192 );
        return unless defined $tail;
    }
    else {
        return;
    }
    return $status;
}

sub socks_request_bytes {
    my ( $dest_host, $dest_port ) = @_;
    if ( valid_b32($dest_host) || $dest_host eq 'localhost' ) {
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
    my $reply = read_socks_reply( $sock, $deadline );
    if ( !defined $reply ) {
        close $sock or return 'close';
        return 'reply';
    }
    if ( $reply != 0 ) {
        close $sock or return 'close';
        return 'refused';
    }
    if ( !write_all( $sock, "PING $token\n", $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $buffer = '';
    my $line   = read_line_buf( $sock, \$buffer, $deadline, 512 );
    close $sock or return 'close';
    return 'payload' unless defined $line && $line eq "PONG $token\n";
    return 'ok';
}

sub probe_socks_positive {
    my ( $proxy_port, $dest_host, $dest_port, $token, $seconds ) = @_;
    my $deadline       = time() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_socks_positive( $proxy_port, $dest_host, $dest_port, $token,
            $deadline );
        ok_probe('socks') if $result eq 'ok';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'socks', $failure_reason );
    return;
}

sub attempt_socks_negative {
    my ( $proxy_port, $target_host, $target_port, $deadline ) = @_;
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
    my $reply = read_socks_reply( $sock, $deadline );
    close $sock or return 'close';
    return 'reply' unless defined $reply;
    return "ok:$reply" if $reply != 0;
    return 'unexpected';
}

sub probe_socks_negative {
    my ( $proxy_port, $target_host, $target_port, $seconds, $side ) = @_;
    my $deadline       = time() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result =
          attempt_socks_negative( $proxy_port, $target_host, $target_port,
            $deadline );
        if ( $result =~ /\A ok: ([0-9]{1,3}) \z/x ) {
            my $expected =
              $target_host eq "192.0.2.1" && $side eq "native" ? 8 : 2;
            fail_probe( "socks-negative", "reply" ) unless $1 == $expected;
            ok_probe("socks-negative reply=$1");
        }
        fail_probe( 'socks-negative', 'accepted' ) if $result eq 'unexpected';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'socks-negative', $failure_reason );
    return;
}

sub attempt_tcp_tunnel {
    my ( $port, $token, $deadline ) = @_;
    my $sock = connect_loopback( $port, $deadline );
    return 'connect' unless defined $sock;
    if ( !write_all( $sock, "PING $token\n", $deadline ) ) {
        close $sock or return 'close';
        return 'write';
    }
    my $buffer = '';
    my $line   = read_line_buf( $sock, \$buffer, $deadline, 512 );
    close $sock or return 'close';
    return 'payload' unless defined $line && $line eq "PONG $token\n";
    return 'ok';
}

sub probe_tcp_tunnel {
    my ( $port, $token, $seconds ) = @_;
    my $deadline       = time() + $seconds;
    my $failure_reason = 'deadline';
    while ( remaining($deadline) > 0 ) {
        my $result = attempt_tcp_tunnel( $port, $token, $deadline );
        ok_probe('tcp-tunnel') if $result eq 'ok';
        $failure_reason = $result;
        nap_short($deadline);
    }
    fail_probe( 'tcp-tunnel', $failure_reason );
    return;
}

sub handle_http_backend {
    my ( $client, $token ) = @_;
    $client->blocking(0);
    my $deadline = time() + 10;
    my ( $header, $rest ) =
      read_until_marker( $client, "\r\n\r\n", $deadline, 8192 );
    return unless defined $header;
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

sub serve_http {
    my ( $port, $token ) = @_;
    my $listener = IO::Socket::INET->new(
        LocalAddr => '127.0.0.1',
        LocalPort => $port,
        Proto     => 'tcp',
        Listen    => 16,
        ReuseAddr => 1
    ) or fail_probe( 'serve-http', 'bind' );
    print "PROXY_PROBE_SERVER serve-http\n"
      or fail_probe( 'serve-http', 'write' );
    while (1) {
        my $client = $listener->accept();
        next unless defined $client;
        handle_http_backend( $client, $token );
        close $client or fail_probe( 'serve-http', 'close' );
    }
    return;
}

sub handle_tcp_backend {
    my ( $client, $token ) = @_;
    $client->blocking(0);
    my $deadline = time() + 10;
    my $buffer   = '';
    my $line     = read_line_buf( $client, \$buffer, $deadline, 512 );
    return unless defined $line && $line eq "PING $token\n";
    return write_all( $client, "PONG $token\n", $deadline );
}

sub serve_tcp {
    my ( $port, $token ) = @_;
    my $listener = IO::Socket::INET->new(
        LocalAddr => '127.0.0.1',
        LocalPort => $port,
        Proto     => 'tcp',
        Listen    => 16,
        ReuseAddr => 1
    ) or fail_probe( 'serve-tcp', 'bind' );
    print "PROXY_PROBE_SERVER serve-tcp\n"
      or fail_probe( 'serve-tcp', 'write' );
    while (1) {
        my $client = $listener->accept();
        next unless defined $client;
        handle_tcp_backend( $client, $token );
        close $client or fail_probe( 'serve-tcp', 'close' );
    }
    return;
}

sub run_service {
    my ( $serve, @args ) = @_;
    @args == 2 or usage_fail();
    my ( $port, $token ) = @args;
    usage_fail() unless valid_port($port) && valid_token($token);
    return $serve->( $port, $token );
}

sub run_positive {
    my ( $probe, @args ) = @_;
    @args == 6 or usage_fail();
    my ( $proxy_host, $proxy_port, $dest_host, $dest_port, $token, $seconds ) =
      @args;
    usage_fail()
      unless $proxy_host eq '127.0.0.1'
      && valid_port($proxy_port)
      && valid_b32($dest_host)
      && valid_port($dest_port)
      && valid_token($token)
      && valid_deadline($seconds);
    return $probe->( $proxy_port, $dest_host, $dest_port, $token, $seconds );
}

sub run_tunnel {
    my @args = @_;
    @args == 4 or usage_fail();
    my ( $local_host, $port, $token, $seconds ) = @args;
    usage_fail()
      unless $local_host eq '127.0.0.1'
      && valid_port($port)
      && valid_token($token)
      && valid_deadline($seconds);
    return probe_tcp_tunnel( $port, $token, $seconds );
}

sub run_negative {
    my ( $probe, @args ) = @_;
    @args == 6 or usage_fail();
    my ( $proxy_host, $proxy_port, $target_host, $target_port, $seconds, $side )
      = @args;
    usage_fail()
      unless $proxy_host eq '127.0.0.1'
      && ( $side eq "native" || $side eq "java" )
      && valid_port($proxy_port)
      && valid_negative_target($target_host)
      && valid_port($target_port)
      && valid_deadline($seconds);
    return $probe->( $proxy_port, $target_host, $target_port, $seconds, $side );
}

my %dispatch = (
    'serve-http' => sub { return run_service( \&serve_http, @_ ) },
    'serve-tcp'  => sub { return run_service( \&serve_tcp,  @_ ) },
    'http-proxy' => sub { return run_positive( \&probe_http_proxy,     @_ ) },
    'socks'      => sub { return run_positive( \&probe_socks_positive, @_ ) },
    'tcp-tunnel'    => \&run_tunnel,
    'http-negative' => sub { return run_negative( \&probe_http_negative, @_ ) },
    'socks-negative' =>
      sub { return run_negative( \&probe_socks_negative, @_ ) },
);
@ARGV >= 2 or usage_fail();
my $mode = shift @ARGV;
exists $dispatch{$mode} or usage_fail();
$dispatch{$mode}->(@ARGV);
