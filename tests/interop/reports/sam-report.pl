#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
# Convert an isolated SAM comparison into supervisor evidence. Never start peers.
use 5.016;
use strict;
use warnings;
use JSON::PP;
use Fcntl qw(O_WRONLY O_CREAT O_EXCL);

@ARGV == 10 or die "usage: sam-report.pl TSV NEW_DIR STATUS NATIVE_SHA JAVA_SHA PLATFORM ARCH COMPILER PROVIDER SECONDS\n";
my ( $input, $dir, $status, $native, $java, $os, $arch, $compiler, $provider, $seconds ) = @ARGV;
die "invalid native revision\n" unless $native =~ /\A[0-9a-f]{40}\z/x && $native ne ('0' x 40);
die "unexpected Java revision\n" unless $java eq 'a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7';
die "expected distinct project revisions\n" if $native eq $java;
for my $label ( $os, $arch, $compiler, $provider ) {
    die "invalid build metadata\n" unless $label =~ /\A[A-Za-z0-9._+-]{1,64}\z/x;
}
die "invalid probe status\n" unless $status =~ /\A(?:0|[1-9][0-9]{0,2})\z/x && $status <= 255;
die "invalid duration\n" unless $seconds =~ /\A(?:0|[1-9][0-9]{0,3})\z/x && $seconds <= 3600;

# Pin the complete ordered contract independently of the reported expectations.
my @contract = (
    [ 'MIN=3 MAX=3',       '3.0' ],
    [ 'MIN=3.0 MAX=3',     '3.0' ],
    [ 'MIN=3.0.0 MAX=3',   'NOVERSION' ],
    [ 'MIN=3.0 MAX=3.1.5', '3.1' ],
    [ 'MIN=3.2 MAX=3.2.0', '3.2' ],
    [ 'MIN=3.2.0 MAX=3.2', 'NOVERSION' ],
    [ 'MIN=3.2.0 MAX=3.3', '3.3' ],
    [ 'MIN=3.3.0',         'NOVERSION' ],
);

sub read_evidence {
    my ($path) = @_;
    return '' unless -f $path && !-l $path;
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

my @lines = split /\n/x, read_evidence($input), -1;
my $header = shift @lines;
my $valid_header = defined $header && $header eq "case\texpected\tjava\tnative";
my $last = pop @lines;
my $invalid = !$valid_header || !defined $last || $last ne '' || @lines != @contract;
my $reply = qr/(?:[0-9]+\.[0-9]+|INVALID|NOVERSION)/x;
my @cases;
my $failures = 0;
for my $i ( 0 .. $#contract ) {
    my ( $bounds, $expected ) = @{ $contract[$i] };
    my $row = { bounds => $bounds, expected => $expected, result => 'INFRASTRUCTURE_ERROR' };
    push @cases, $row;
    my $prefix = "$bounds\t$expected";
    if ( !$valid_header || !defined $lines[$i] ||
         $lines[$i] !~ /\A\Q$prefix\E\t($reply)\t($reply)\z/x ) {
        $invalid = 1;
        next;
    }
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

# Keep observed mismatches even if a later request failed. Incomplete runs
# cannot establish a passing result for any of the other cases.
$invalid = 1 if $status != ( $failures ? 1 : 0 );
my $errors = 0;
for my $row (@cases) {
    next if $row->{result} eq 'FAIL';
    if ($invalid) { ++$errors }
    else { $row->{result} = 'PASS' }
}
my $result = $invalid ? 'INFRASTRUCTURE_ERROR' : $failures ? 'FAIL' : 'PASS';
my %meta = (
    scenario => 'TEST-0424', java_sha => $java, native_sha => $native,
    platform => $os, architecture => $arch, compiler => $compiler, provider => $provider,
    topology => 'isolated-loopback', roles => 'Perl-client.Java-and-native-bridges',
    configuration => 'SAM-HELLO-no-auth', probe_status => 0 + $status,
    duration_seconds => 0 + $seconds, result => $result,
);
my $json = JSON::PP->new->canonical->pretty->encode({ %meta, cases => \@cases });
my $tests = scalar @cases;
my $xml = qq{<testsuite name="TEST-0424" tests="$tests" failures="$failures" errors="$errors" time="$seconds">\n<properties>\n};
my $md = "## SAM HELLO ($result)\n\n";
# Only allowlisted ASCII values and fixed contract strings reach XML or Markdown.
for my $key ( sort keys %meta ) {
    $xml .= qq{<property name="$key" value="$meta{$key}"/>\n};
    $md .= "- $key = $meta{$key}\n";
}
$xml .= "</properties>\n";
$md .= "\n| Bounds | Expected | Java | Native | Result |\n|---|---|---|---|---|\n";
for my $row (@cases) {
    my ( $bounds, $expected, $j, $n, $verdict ) = @{$row}{qw(bounds expected java native result)};
    $j //= '-';
    $n //= '-';
    $md .= "| $bounds | $expected | $j | $n | $verdict |\n";
    $xml .= qq{<testcase classname="SAM.HELLO" name="$bounds">};
    $xml .= qq{<failure message="Expected $expected, Java $j, native $n"/>} if $verdict eq 'FAIL';
    $xml .= qq{<error message="Missing, malformed or inconsistent probe evidence"/>} if $verdict eq 'INFRASTRUCTURE_ERROR';
    $xml .= "</testcase>\n";
}
$xml .= "</testsuite>\n";

mkdir $dir, 0700 or die "cannot create new output directory\n";
for my $artifact ( [ 'sam.json', $json ], [ 'sam.xml', $xml ], [ 'sam.md', $md ] ) {
    my ( $file, $body ) = @$artifact;
    sysopen my $out, "$dir/$file", O_WRONLY | O_CREAT | O_EXCL, 0600 or die "cannot create $file\n";
    print {$out} $body or die "cannot write $file\n";
    close $out or die "cannot close $file\n";
}
exit( $invalid ? 2 : $failures ? 1 : 0 );
