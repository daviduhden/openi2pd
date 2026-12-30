#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
# Exercise SAM 3.2 STREAM on both bridges of the isolated mixed-router job.
package Openi2pd::SAMStreamExchange;

use 5.016;
use strict;
use warnings;
use File::Basename qw(dirname);
use lib dirname(__FILE__) . '/../lib';
use Openi2pd::InteropIsolation ();
use IO::Select;
use IO::Socket::INET;

my $phase = 'network isolation';
my %ports = ( java => 28657, native => 28656 );

sub send_all {
    my ( $socket, $data ) = @_;
    my $offset = 0;
    while ( $offset < length $data ) {
        my $sent = syswrite $socket, $data, length($data) - $offset, $offset;
        die "SAM write failed during $phase\n" unless $sent;
        $offset += $sent;
    }
    return;
}

# Read only through LF. A reply and the first binary octets may arrive together.
sub read_line {
    my ($socket) = @_;
    my $line = '';
    while ( length($line) < 1024 ) {
        my $count = sysread $socket, my $byte, 1;
        die "incomplete SAM line during $phase\n" unless $count;
        $line .= $byte;
        return $line if $byte eq "\n";
    }
    die "oversized SAM line during $phase\n";
}

# Java 2.14.1 sends a timestamp PING after three idle minutes on a 3.2
# session. Keep those sockets alive while another session builds tunnels.
my @controls;
sub await_read {
    my @handles = @_;
    my %waiting = map { fileno($_) => 1 } @handles;
    my $select = IO::Select->new( @handles, @controls );
    my $available;
    while ( !defined $available ) {
        my @ready = $select->can_read();
        die "SAM wait failed during $phase\n" unless @ready;
        for my $handle (@ready) {
            if ( $waiting{ fileno($handle) } ) {
                $available = $handle;
                next;
            }
            my $line = read_line($handle);
            my ($stamp) = $line =~ / \A PING[ ] ([0-9]{1,19}) \n \z /x;
            die "unexpected SAM control reply during $phase\n" unless defined $stamp;
            send_all( $handle, "PONG $stamp\n" );
        }
    }
    return $available;
}

sub expect_line {
    my ( $socket, $expected ) = @_;
    await_read($socket);
    my $line = read_line($socket);
    return if $line eq $expected;
    # Never print MESSAGE, destinations, or arbitrary data from either bridge.
    my $failure = qr/ CANT_REACH_PEER | CONNECTION_REFUSED | TIMEOUT | I2P_ERROR /x;
    my ($result) = $line =~ / \A STREAM[ ]STATUS[ ]RESULT= ($failure) (?:[ ]|\n) /x;
    die "SAM $result during $phase\n" if defined $result;
    die "unexpected SAM reply during $phase\n";
}

sub open_bridge {
    my ($bridge) = @_;
    my $socket = IO::Socket::INET->new(
        PeerAddr => '127.0.0.1',
        PeerPort => $ports{$bridge},
        Proto    => 'tcp',
        Timeout  => 5,
    ) or die "missing $bridge SAM listener during $phase\n";
    binmode $socket or die "cannot select binary SAM mode\n";
    send_all( $socket, "HELLO VERSION MIN=3.2 MAX=3.2\n" );
    expect_line( $socket, "HELLO REPLY RESULT=OK VERSION=3.2\n" );
    return $socket;
}

sub request_session {
    my ( $socket, $id ) = @_;
    $phase = "$id SESSION CREATE";
    # Match the one-hop LeaseSet2 profile used by MixedRouterExchange.
    send_all( $socket,
        "SESSION CREATE STYLE=STREAM ID=$id DESTINATION=TRANSIENT SIGNATURE_TYPE=7 "
          . "i2cp.leaseSetType=3 i2cp.leaseSetEncType=4 i2p.streaming.profile=2 "
          . "inbound.length=1 inbound.lengthVariance=0 inbound.quantity=1 "
          . "outbound.length=1 outbound.lengthVariance=0 outbound.quantity=1 "
          . "shouldBundleReplyInfo=true\n" );
    return;
}

sub session_prefix {
    my ($line) = @_;
    # Capture only the 384-byte public prefix of the 679-byte key file.
    # The type 7, crypto 0 certificate is 05 00 04 00 07 00 00. Its final
    # byte shares a Base64 quartet with private data in SESSION STATUS.
    my $status = 'SESSION STATUS RESULT=OK DESTINATION=';
    my $public = qr/ [A-Za-z0-9~-]{512} /x;
    my $tail   = qr/ BQAEAAcAA [A-P] [A-Za-z0-9~-]{383} [AQgw] == /x;
    my ($prefix) = $line =~ / \A \Q$status\E ($public) $tail \n \z /x;
    die "invalid SAM session reply during $phase\n" unless defined $prefix;
    return $prefix;
}

sub named_destination {
    my ( $line, $prefix ) = @_;
    my $destination = $prefix . 'BQAEAAcAAA==';
    die "invalid SAM public destination during $phase\n"
      unless $line eq "NAMING REPLY RESULT=OK NAME=ME VALUE=$destination\n";
    return $destination;
}

sub session_destination {
    my ( $socket, $id ) = @_;
    $phase = "$id SESSION STATUS";
    my $prefix = session_prefix( read_line($socket) );
    $phase = "$id NAMING LOOKUP";
    send_all( $socket, "NAMING LOOKUP NAME=ME\n" );
    await_read($socket);
    my $destination = named_destination( read_line($socket), $prefix );
    push @controls, $socket;
    return $destination;
}

sub expect_bytes {
    my ( $socket, $expected ) = @_;
    my $offset = 0;
    while ( $offset < length $expected ) {
        await_read($socket);
        my $size = length($expected) - $offset;
        my $count = sysread $socket, my $data, ( $size > 8192 ? 8192 : $size );
        die "short SAM payload during $phase\n" unless $count;
        die "SAM payload mismatch during $phase\n"
          unless $data eq substr( $expected, $offset, $count );
        $offset += $count;
    }
    return;
}

sub payload {
    my ($tag) = @_;
    # Number each block so that moving or repeating a whole block is visible.
    # The body exceeds both a native SAM read and its pending-send byte limit.
    my $octets = pack 'C*', 0 .. 255;
    return join '', map { pack( 'CC', $tag, $_ ) . $octets } 0 .. 255;
}

sub transfer {
    my ( $writer, $reader, $tag ) = @_;
    my $body = payload($tag);
    send_all( $writer, $body );
    expect_bytes( $reader, $body );
    return length $body;
}

sub expect_eof {
    my ($socket) = @_;
    await_read($socket);
    my $count = sysread $socket, my $extra, 1;
    die "missing EOF or trailing SAM data during $phase\n"
      unless defined $count && $count == 0;
    return;
}

sub exchange {
    my ( $source, $sink, $from, $to ) = @_;
    my $case = "$source->{bridge}-to-$sink->{bridge}";
    my $forward = "\x00\xff\r\nPING\n" . pack( 'n', $from );
    my $reverse = "\xff\x00\nPONG\r\n" . pack( 'n', $to );
    my $port_header = "FROM_PORT=$from TO_PORT=$to";
    my $ok = "STREAM STATUS RESULT=OK\n";
    $phase = "$case ACCEPT";
    my $accept = open_bridge( $sink->{bridge} );
    # Submit each command and its first application bytes together. Neither
    # direction may lose bytes or interpret the embedded LF as a command.
    send_all( $accept, "STREAM ACCEPT ID=$sink->{id} SILENT=false\n" . $reverse );
    expect_line( $accept, $ok );
    $phase = "$case CONNECT";
    my $connect = open_bridge( $source->{bridge} );
    send_all( $connect, "STREAM CONNECT ID=$source->{id} SILENT=false "
          . "DESTINATION=$sink->{destination} $port_header\n" . $forward );
    expect_line( $connect, $ok );
    $phase = "$case peer header";
    expect_line( $accept, "$source->{destination} $port_header\n" );
    $phase = "$case CONNECT prefix";
    expect_bytes( $accept, $forward );
    $phase = "$case ACCEPT prefix";
    expect_bytes( $connect, $reverse );
    $phase = "$case forward transfer";
    my $sent = length($forward) + transfer( $connect, $accept, $from % 256 );
    $phase = "$case reverse transfer";
    my $received = length($reverse) + transfer( $accept, $connect, $to % 256 );
    $phase = "$case stream close";
    shutdown $connect, 1 or die "SAM shutdown failed during $phase\n";
    expect_eof($accept);
    expect_eof($connect);
    close $connect or die "cannot close SAM connector during $phase\n";
    close $accept or die "cannot close SAM acceptor during $phase\n";
    return join "\t", $case, $from, $to, $sent, $received, 'PASS';
}

unless (caller) {
    my $preflight = @ARGV == 1 && $ARGV[0] eq '--check-isolation';
    die "usage: sam-stream-exchange.pl --check-isolation | --isolated-netid-42 28657 28656\n"
      unless $preflight || ( @ARGV == 3 && $ARGV[0] eq '--isolated-netid-42'
        && $ARGV[1] eq $ports{java} && $ARGV[2] eq $ports{native} );
    local $SIG{PIPE} = 'IGNORE';
    local $SIG{ALRM} = sub {
        warn "SAM stream deadline exceeded during $phase\n";
        exit 124;
    };
    alarm 480;
    Openi2pd::InteropIsolation::require_private_network();
    exit 0 if $preflight;

    # Check both listeners before asking either router to create a destination.
    my %sessions;
    my @ids = qw(native1 java1 native2 java2);
    for my $id (@ids) {
        my $bridge = substr $id, 0, -1;
        $phase = "$id HELLO";
        $sessions{$id} = { id => $id, bridge => $bridge, socket => open_bridge($bridge) };
    }
    # Submit all four creates before waiting. A slow tunnel build must not leave
    # a different bridge idle between HELLO and its first session command.
    my %pending;
    for my $id (@ids) {
        my $socket = $sessions{$id}{socket};
        request_session( $socket, $id );
        $pending{ fileno($socket) } = $id;
    }
    my %seen;
    while (%pending) {
        $phase = 'waiting for ' . join( ', ', sort values %pending );
        my $socket = await_read( map { $sessions{$_}{socket} } values %pending );
        my $id = delete $pending{ fileno($socket) };
        my $destination = session_destination( $socket, $id );
        die "reused SAM destination during $phase\n" if $seen{$destination}++;
        $sessions{$id}{destination} = $destination;
    }

    my @cases = (
        [ 'java1',   'native1', 31001, 41001 ],
        [ 'native1', 'java1',   31002, 41002 ],
        [ 'java2',   'java1',   31003, 41003 ],
        [ 'native2', 'native1', 31004, 41004 ],
    );
    my @rows;
    for my $pair (@cases) {
        my ( $source, $sink, $from, $to ) = @$pair;
        push @rows, exchange( $sessions{$source}, $sessions{$sink}, $from, $to );
    }
    for my $socket (@controls) {
        close $socket or die "cannot close SAM control connection\n";
    }
    print "case\tfrom_port\tto_port\tforward_bytes\treverse_bytes\tresult\n",
      join( "\n", @rows ), "\n" or die "cannot write SAM stream evidence\n";
    close STDOUT or die "cannot close SAM stream evidence\n";
    alarm 0;
    exit 0;
}

1;

__END__

=head1 NAME

sam-stream-exchange.pl - isolated SAM 3.2 binary stream comparison

=head1 CONTRACT

Run only in the manual mixed-router job as an unprivileged user.
C<--check-isolation> requires the Linux network namespace bound at
F</run/netns/interop>, only loopback, matching nonzero real, effective,
saved and filesystem IDs, no supplementary groups, empty capability
sets and no-new-privileges before router startup. It opens no sockets.
C<--isolated-netid-42 28657 28656> repeats these checks and runs the exchange.
The supervisor owns the private network,
the Java and native listeners in that order, and their revision and provider
metadata. The client checks Linux loopback isolation and uses core Perl 5.16
modules IO::Select and IO::Socket::INET. It accepts no destinations, files,
credentials or payloads. All identities are transient.

The 480-second deadline covers all sessions and four transfers. Exit zero
and a complete TSV require both mixed directions, two same-router controls,
exact verbose peer and port headers, binary prefixes immediately following
each command, both 66,048-byte bodies and EOF without trailing bytes. Counts
include the prefixes. Failure exits nonzero with a phase diagnostic on stderr.
The client emits no partial pass rows or peer data.

=cut
