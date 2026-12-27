#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check interop CTest verdicts.
#
# Compile-free guard for the manual Java interoperability job. It fails
# unless the JUnit XML contains exactly the named testcases and every
# one has status=run with no failure, error or skipped element.
use 5.016;
use strict;
use warnings;

@ARGV >= 2
  or die "usage: check-ctest-verdicts.pl REPORT.xml TEST_NAME...\n";
my $report = shift @ARGV;
open my $input, '<:raw', $report
  or die "cannot open $report: $!\n";
my $xml = do { local $/ = undef; <$input> };
close $input or die "cannot close $report: $!\n";

my %seen;
my @errors;
while ( $xml =~ m{ <testcase \b ([^>]*?) (?: /> | > (.*?) </testcase> ) }sgx ) {
    my ( $attrs, $body ) = ( $1, defined $2 ? $2 : '' );
    my ($name) = $attrs =~ /\bname="([^"]+)"/x;
    next unless defined $name;
    if ( $seen{$name}++ ) {
        push @errors, "duplicate testcase $name";
        continue;
    }
    my ($status) = $attrs =~ /\bstatus="([^"]+)"/x;
    push @errors, "$name has status $status"
      if defined $status && $status ne 'run';
    push @errors, "$name contains failure/error/skipped"
      if $body =~ m{ <(?:failure|error|skipped)\b }x;
    push @errors, "$name is disabled" if $attrs =~ /\bdisabled="(?:true|1)"/x;
}
for my $expected (@ARGV) {
    push @errors, "missing testcase $expected" unless $seen{$expected};
}
for my $name ( sort keys %seen ) {
    push @errors, "unexpected testcase $name"
      unless grep { $_ eq $name } @ARGV;
}
if (@errors) {
    print STDERR "interop verdict failures:\n";
    print STDERR "  $_\n" for @errors;
    exit 1;
}
print scalar(@ARGV) . " interop verdicts passed\n";
exit 0;

__END__

=head1 NAME

check-ctest-verdicts.pl - require exact successful interop CTest cases

=head1 SYNOPSIS

    perl tests/interop/check-ctest-verdicts.pl REPORT.xml NAME...

=head1 CONTRACT

The XML report must contain exactly the named testcases. Each testcase
must have C<status="run"> when that attribute is present and must not
contain a C<failure>, C<error> or C<skipped> element. Duplicate,
unexpected, missing or failed cases exit 1. The script reads only the
supplied report and never invokes CTest or a compiler.

=cut
