#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Exercise private application credential provisioning without
# disclosing generated tokens or verifiers in TAP diagnostics.

use 5.016;
use strict;
use warnings;
use Cwd         qw(getcwd);
use Digest::SHA qw(sha256_hex);
use File::Temp  qw(tempdir tempfile);
use IPC::Open3  qw(open3);
use FindBin     qw($Bin);
use Test::More;

plan skip_all => 'POSIX provisioning only' if $^O eq 'MSWin32';

sub read_record {
    my ($path) = @_;
    open my $in, '<:raw', $path or die "Cannot open output\n";
    my @info = stat $in;
    is( $info[2] & oct(q{777}), oct(q{600}), 'private mode' );
    my $line = <$in>;
    ok( !defined scalar <$in>, 'single record' );
    close $in or die "Cannot close output\n";
    chomp $line;
    return $line;
}

my $script = "$Bin/../scripts/provision-client-auth.pl";

sub invoke {
    my (@args) = @_;
    my ( $capture, $path ) = tempfile( UNLINK => 1 );
    my $sink = '>&' . fileno($capture);
    my $pid  = open3( my $input, $sink, $sink, $^X, $script, @args );
    close $input               or die "Cannot close input\n";
    waitpid( $pid, 0 ) == $pid or die "Cannot wait for helper\n";
    my $status = $?;
    seek $capture, 0, 0 or die "Cannot rewind output\n";
    local $/ = undef;
    my $text = <$capture> // q{};
    close $capture or die "Cannot close capture\n";
    ok( $text !~ /[0-9a-f]{64}/xms, 'no credential material in output' );
    return $status;
}

my $previous = getcwd();
my $root     = tempdir( CLEANUP => 1 );
chdir $root or die "Cannot enter temporary directory\n";
ok( invoke( 'sam', 'one', 'one' ) != 0, 'duplicate refused' );
ok( invoke( 'sam', '../bad' ) != 0, 'path refused' );
for my $service (qw(sam i2cp http)) {
    is( invoke( $service, 'one' ), 0, 'fresh provision' );
    my $dir   = "$service-clients";
    my $token = read_record("$dir/one.token");
    ok( $token =~ /\A[0-9a-f]{64}\z/xms, '256-bit token encoding' );
    my $policy_verifier = read_record("$dir/$service.auth");
    my $prefix          = "$service:one:";
    my $input = $service eq 'http' ? "one:openi2pd:$token" : $prefix . $token;
    ok( $policy_verifier eq $prefix . sha256_hex($input), 'scoped verifier' );
    ok( invoke( $service, 'one' ) != 0,                   'refuse overwrite' );
    ok( read_record("$dir/one.token") eq $token,          'original retained' );
}
my $pair = tempdir( DIR => $root );
chdir $pair or die "Cannot enter fresh directory\n";
is( invoke( 'sam', 'one', 'two' ), 0, 'independent credentials per account' );
ok(
    read_record('sam-clients/one.token') ne
      read_record('sam-clients/two.token'),
    'distinct random sources per request'
);
chdir 'sam-clients' or die "Cannot enter private policy directory\n";
my $old = read_record('one.token');
is( invoke( 'rotate', 'one' ), 0, 'local replacement' );
my $new = read_record('sam-rotation/one.token');
ok( $old ne $new,                   'fresh token' );
ok( invoke( 'rotate', 'two' ) != 0, 'refuse staging reuse' );
rename 'sam-rotation', 'issued' or die "Cannot archive staging directory\n";
is( invoke( 'revoke', 'two' ), 0, 'remove one user' );
ok( read_record('sam.auth') eq 'sam:one:' . sha256_hex("sam:one:$new"),
    'retain rotated account' );
ok( invoke( 'revoke', 'one' ) != 0,    'refuse empty policy' );
ok( invoke( 'revoke', 'absent' ) != 0, 'unknown user' );
rename 'sam-rotation', 'revoked' or die "Cannot retire staging directory\n";
my $policy = read_record('sam.auth');
open my $duplicate, '>>:raw', 'sam.auth' or die "Cannot open policy\n";
print {$duplicate} "$policy\n" or die "Cannot append policy\n";
close $duplicate               or die "Cannot close policy\n";
ok( invoke( 'rotate', 'one' ) != 0,
    'reject duplicate account before rotation' );
ok( !-e 'sam-rotation', 'no output staged for duplicate account' );
chdir $previous or die "Cannot restore directory\n";
done_testing();
