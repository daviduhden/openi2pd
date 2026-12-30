#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
# Compare HELLO replies from two isolated, unauthenticated SAM bridges.
use 5.016;
use strict;
use warnings;
use FindBin qw($Bin);
use lib "$Bin/lib";
use Openi2pd::InteropIsolation ();
use IO::Socket::INET;

@ARGV == 2 or die "usage: sam-version-probe.pl JAVA_PORT NATIVE_PORT\n";
for my $port (@ARGV) {
    if ( $port !~ /\A[1-9][0-9]{0,4}\z/x || $port > 65535 ) {
        die "invalid SAM port\n";
    }
}
die "expected distinct SAM ports\n" if $ARGV[0] == $ARGV[1];
die "expected Java and native SAM listeners\n"
  unless $ARGV[0] eq '28657' && $ARGV[1] eq '28656';
Openi2pd::InteropIsolation::require_private_network();

# A new connection is required even after a successful negotiation.
# Never print arbitrary peer data or request a session.
sub negotiate {
    my ( $port, $bounds ) = @_;
    my $socket = IO::Socket::INET->new(
        PeerAddr => '127.0.0.1',
        PeerPort => $port,
        Proto    => 'tcp',
        Timeout  => 3,
    ) or die "SAM connection failed on port $port\n";
    my $request = "HELLO VERSION $bounds\n";
    while ( length $request ) {
        my $sent = syswrite $socket, $request;
        die "SAM send failed on port $port\n" unless $sent;
        substr $request, 0, $sent, '';
    }
    my $reply = '';
    while ( length($reply) < 128 ) {
        my $count = sysread $socket, my $byte, 1;
        die "incomplete SAM reply on port $port\n" unless $count;
        $reply .= $byte;
        last if $byte eq "\n";
    }
    close $socket or die "SAM close failed on port $port\n";
    return 'NOVERSION' if $reply eq "HELLO REPLY RESULT=NOVERSION\n";
    my $ok = qr/HELLO[ ]REPLY[ ]RESULT=OK[ ]VERSION=/x;
    if ( $reply =~ /\A $ok ([0-9]+\.[0-9]+)\n\z/x ) {
        return $1;
    }
    return 'INVALID';
}

# Keep independent expectations so identical incorrect replies also fail.
my @cases = (
    [ 'MIN=3 MAX=3',       '3.0' ],
    [ 'MIN=3.0 MAX=3',     '3.0' ],
    [ 'MIN=3.0.0 MAX=3',   'NOVERSION' ],
    [ 'MIN=3.0 MAX=3.1.5', '3.1' ],
    [ 'MIN=3.2 MAX=3.2.0', '3.2' ],
    [ 'MIN=3.2.0 MAX=3.2', 'NOVERSION' ],
    [ 'MIN=3.2.0 MAX=3.3', '3.3' ],
    [ 'MIN=3.3.0',         'NOVERSION' ],
);
local $SIG{PIPE} = 'IGNORE';
local $SIG{ALRM} = sub { die "SAM comparison deadline exceeded\n" };
alarm 30;
my $failed = 0;
print "case\texpected\tjava\tnative\n" or die "cannot write SAM evidence\n";
for my $case (@cases) {
    my ( $bounds, $expected ) = @$case;
    my ( $java, $native ) = map { negotiate( $_, $bounds ) } @ARGV;
    print "$bounds\t$expected\t$java\t$native\n" or die "cannot write SAM evidence\n";
    $failed = 1 if $java ne $expected || $native ne $expected;
}
close STDOUT or die "cannot close SAM evidence\n";
alarm 0;
exit $failed;

__END__

=head1 NAME

sam-version-probe.pl - compare eight isolated SAM greetings

=head1 CONTRACT

Use only the manual job's isolated Java and native loopback listeners
on ports 28657 and 28656, respectively. One 30 second
deadline covers all connections. Each reply is bounded to 128 bytes.
Exit zero requires both bridges to match all independent expectations.
TSV contains fixed case names, versions and classifications only.

=cut
