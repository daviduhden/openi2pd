#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Generate application tokens in a new private POSIX directory.
# Arguments contain only the service name and public account names.
# A verifier file is published last, after all client files close.

use 5.016;
use strict;
use warnings;
use Digest::SHA qw(sha256_hex);
use Fcntl qw(O_WRONLY O_CREAT O_EXCL O_RDONLY O_NONBLOCK LOCK_EX LOCK_NB);

sub write_private {
    my ($path, $contents) = @_;
    sysopen my $out, $path, O_WRONLY | O_CREAT | O_EXCL, 0600
        or die "Cannot create private output\n";
    print {$out} $contents or die "Cannot write private output\n";
    close $out or die "Cannot close private output\n";
    return;
}

sub check_inputs {
    my ($service, @names) = @_;
    die "Usage: provision-client-auth.pl sam|i2cp|http USER [USER ...] or rotate|revoke USER\n"
        if !defined $service || $service !~ /\A(?:sam|i2cp|http)\z/xms || !@names || @names > 64;
    my %seen;
    for my $name (@names) {
        die "Invalid account list\n"
            if $name !~ /\A[a-zA-Z0-9_-]{1,32}\z/xms || $seen{$name}++;
    }
    die "POSIX provisioning required\n" if $^O eq 'MSWin32';
    my @parent = stat q{.};
    die "Use a private working directory\n"
        if !@parent || $parent[4] != $> || ($parent[2] & oct q{077});
    return;
}

sub random_token {
    open my $rng, '<:raw', '/dev/urandom' or die "Random source unavailable\n";
    my $length = read $rng, my $bytes, 32;
    close $rng or die "Random source close failed\n";
    die "Random source failed\n" if !defined $length || $length != 32;
    return unpack 'H*', $bytes;
}

# The caller retains the locked descriptor through replacement.
sub read_sam_policy {
    my ($in) = @_;
    my @info = stat $in;
    die "Unsafe SAM policy\n" if !@info || !-f $in || $info[3] != 1
        || $info[4] != $> || ($info[2] & oct q{077}) || !$info[7] || $info[7] > 8192;
    my $used = read $in, my $records, 8193;
    die "Incomplete SAM policy\n" if !defined $used || $used != $info[7];
    return ($records, $info[0], $info[1]);
}

sub without_sam_account {
    my ($records, $name, $action) = @_;
    my %users;
    my $next = q{};
    while (length $records) {
        my ($line, $user) = $records =~ /\A(sam:([a-zA-Z0-9_-]{1,32}):[a-f0-9]{64}\n)/xms;
        die "Invalid SAM policy\n" if !defined $line || $users{$user}++ || keys %users > 64;
        substr $records, 0, length $line, q{};
        $next .= $line if $user ne $name;
    }
    die "Unknown SAM account\n" if !$users{$name};
    die "Cannot revoke final account\n" if $action eq 'revoke' && !length $next;
    return $next;
}

# Run inside a trusted, private data directory. Publish a fresh
# token before swapping sam.auth. A failed operation may leave
# a private staging directory for explicit operator cleanup.
sub change_sam {
    my ($action, @names) = @_;
    check_inputs('sam', @names);
    die "Expected one account\n" if @names != 1;
    my $name = $names[0];
    umask 0077;
    sysopen my $in, 'sam.auth', O_RDONLY | O_NONBLOCK | Fcntl::O_NOFOLLOW()
        or die "Cannot open SAM policy\n";
    flock $in, LOCK_EX | LOCK_NB or die "SAM policy busy\n";
    my ($records, $device, $inode) = read_sam_policy($in);
    my $next = without_sam_account($records, $name, $action);
    my $stage = 'sam-rotation';
    mkdir $stage, 0700 or die "Use a fresh rotation directory\n";
    if ($action eq 'rotate') {
        my $token = random_token();
        my $prefix = "sam:$name:";
        write_private("$stage/$name.token", "$token\n");
        $next .= $prefix . sha256_hex($prefix . $token) . "\n";
    }
    write_private("$stage/policy.new", $next);
    my @current = lstat 'sam.auth';
    die "SAM policy changed\n" if !@current || $current[0] != $device
        || $current[1] != $inode || $current[3] != 1;
    rename "$stage/policy.new", 'sam.auth' or die "Cannot replace SAM policy\n";
    close $in or die "SAM policy close failed\n";
    return;
}

sub provision {
    my ($service, @names) = @_;
    return change_sam($service, @names)
        if defined $service && ($service eq 'rotate' || $service eq 'revoke');
    check_inputs($service, @names);
    umask 0077;
    my $directory = "$service-clients";
    mkdir $directory, 0700 or die "Cannot create a fresh output directory\n";
    chdir $directory or die "Cannot enter private output directory\n";
    my $records = q{};
    for my $name (@names) {
        my $token = random_token();
        my $prefix = "$service:$name:";
        write_private("$name.token", "$token\n");
        # RFC 7616 HA1 is a password equivalent. Keep it private.
        my $input = $service eq 'http' ? "$name:openi2pd:$token" : $prefix . $token;
        $records .= $prefix . sha256_hex($input) . "\n";
    }
    write_private('policy.new', $records);
    rename 'policy.new', "$service.auth" or die "Cannot publish policy\n";
    return;
}

provision(@ARGV);
