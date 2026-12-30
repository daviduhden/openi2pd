# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: shared Linux preflight for the mixed Java/native jobs.

package Openi2pd::InteropIsolation;

use 5.016;
use strict;
use warnings;

# Inspect the process making the connections, including saved identities
# and every capability set inherited across exec. Missing fields are fatal.
sub check_privileges {
    my @lines = @_;
    my %required = map { $_ => qr/ \A 0+ \z /x } qw(CapInh CapPrm CapEff CapBnd CapAmb);
    $required{NoNewPrivs} = qr/ \A 1 \z /x;
    $required{Groups} = qr/ \A \z /x;
    $required{Uid} = $required{Gid} = qr/ \A ([1-9][0-9]*) (?: \s+ \1 ){3} \z /x;
    my %seen;
    for my $line (@lines) {
        next unless $line =~ / \A ([A-Za-z]+): \s* (.*?) \s* \z /x;
        my ( $name, $value ) = ( $1, $2 );
        next unless exists $required{$name};
        die "privilege drop required\n" if $seen{$name}++ || $value !~ $required{$name};
    }
    die "incomplete process privilege information\n" unless keys %seen == keys %required;
    return;
}

sub check_interfaces {
    my @lines = @_;
    my @interfaces = grep { / : /x } @lines;
    die "loopback-only network namespace required\n"
      unless @interfaces == 1 && $interfaces[0] =~ / \A \s* lo: /x;
    return;
}

sub read_snapshot {
    my ($path) = @_;
    open my $file, '<', $path or die "cannot inspect network isolation\n";
    my $text = '';
    while (1) {
        my $count = read $file, my $chunk, 4096;
        die "cannot read isolation information\n" unless defined $count;
        last if !$count;
        $text .= $chunk;
        die "excessive isolation information\n" if length($text) > 65_536;
    }
    close $file or die "cannot close isolation information\n";
    return split /\n/x, $text;
}

sub require_private_network {
    die "unprivileged Linux namespace required\n" if $^O ne 'linux' || $< == 0 || $> == 0;
    # Match the bind mount from "ip netns exec interop" by device and inode.
    # A host or unrelated namespace with only lo is not this job's network.
    my @expected = stat '/run/netns/interop';
    my @actual   = stat '/proc/self/ns/net';
    die "designated interop network namespace required\n"
      unless @expected && @actual && $expected[0] == $actual[0] && $expected[1] == $actual[1];
    check_privileges( read_snapshot('/proc/self/status') );
    check_interfaces( read_snapshot('/proc/self/net/dev') );
    return;
}

1;

__END__

=head1 NAME

Openi2pd::InteropIsolation - require Linux mixed-router job isolation

=head1 CONTRACT

Call C<require_private_network()> before starting routers or accessing any
listener. It reads kernel state directly and dies on missing isolation.
C<check_privileges> and C<check_interfaces> accept individual snapshot lines
for offline regression tests. Neither alone authorizes a connection.

=cut
