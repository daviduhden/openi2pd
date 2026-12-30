#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Linux foreground daemon recovery in a loopback-only netns.
#

=head1 NAME

daemon-recovery.pl - exercise Linux router recovery after a crash

=head1 SYNOPSIS

    perl tests/daemon-recovery.pl /absolute/path/to/i2pd 60
    perl tests/daemon-recovery.pl /absolute/path/to/i2pd 1800
    perl tests/daemon-recovery.pl /absolute/path/to/i2pd 1800 /previous/i2pd

=head1 DESCRIPTION

Run as an unprivileged user in a network namespace with only loopback
up and core dumps disabled. Supply an absolute executable path and the
hold duration in seconds. No standard input is required. The driver
checks PID and log hard-link refusal, readiness, signals, log rotation, recovery
after SIGKILL with the same keys, orderly shutdown and PID cleanup.
After shutdown, each damaged key fixture must produce exit status 1
within 30 seconds. The driver checks the bytes left on disk, restores
the original file and finally starts the intact router again.

With a previous executable, also create a fresh router with that version
and check that upgrading and restarting preserve its configuration and
all three key files. RouterInfo may be republished during the upgrade.

The private temporary directory holds all daemon output and keys.
Never archive it. An external kill of the driver can prevent cleanup.
The driver reports success on stdout and failures on stderr without
printing daemon output, paths or identity digests.

=head1 DEPENDENCIES

Perl 5.16 or later with core modules Digest::SHA, Fcntl, File::Temp,
POSIX and Time::HiRes. Execution requires Linux with F</proc/net/dev>
and a writable F</tmp>. Other platforms only check syntax.

=head1 EXIT STATUS

Zero on success. A rejected precondition, missed deadline, incorrect
status or failed check produces a nonzero exit.

=cut

use strict;
use warnings;
use 5.016;
use Digest::SHA qw(sha256);
use Fcntl       qw(O_RDONLY O_EXCL O_WRONLY O_CREAT LOCK_EX LOCK_NB);
use File::Temp  qw(tempdir);

my ( $binary, $seconds, $previous ) = @ARGV;
die "usage: daemon-recovery.pl /absolute/path/to/i2pd 60|1800 [previous]\n"
  unless ( @ARGV == 2 || @ARGV == 3 )
  && $binary =~ m{ \A/ }x
  && -f $binary
  && -x _
  && $seconds =~ / \A(?:60|1800)\z /x;

sub check_previous_executable {
    my ( $previous_path, $candidate_path ) = @_;
    die "invalid previous executable\n"
      unless $previous_path =~ m{ \A/ }x && -f $previous_path && -x _;
    my @old = stat $previous_path;
    my @new = stat $candidate_path;
    die "distinct executables required\n"
      if !@old || !@new || ( $old[0] == $new[0] && $old[1] == $new[1] );
    return;
}
check_previous_executable( $previous, $binary ) if defined $previous;
die "Linux unprivileged user required\n"        if $^O ne 'linux' || $> == 0;

# The syntax inventory also runs on Windows. Resolve Linux-only
# clock and process primitives after the platform check.
require POSIX;
require Time::HiRes;
open my $devices, '<', '/proc/net/dev'
  or die "cannot inspect network isolation\n";
my @interfaces = grep { / : /x } <$devices>;
close $devices or die "cannot close interface list\n";
die "loopback-only network namespace required\n"
  unless @interfaces == 1 && $interfaces[0] =~ / \A\s*lo: /x;

umask 0077;
my $root = tempdir( 'openi2pd-soak-XXXXXXXX', DIR => '/tmp', CLEANUP => 1 );
my $data = "$root/data";
mkdir $data, 0700 or die "cannot create data directory\n";
my $pidfile = "$root/router.pid";
my $child;
my $interrupted = 0;
my $parent      = $$;
my $log_limit   = 16 * 1024 * 1024;
local $SIG{INT}  = sub { $interrupted = 1 };
local $SIG{TERM} = $SIG{INT};
local $SIG{HUP}  = $SIG{INT};

sub now {
    return Time::HiRes::clock_gettime( Time::HiRes::CLOCK_MONOTONIC() );
}

# Only signal our unreaped direct child. The PID file is evidence,
# never authority for a signal. Clear ownership before reporting exit.
sub poll_exit {
    my $found  = waitpid( $child, POSIX::WNOHANG() );
    my $status = $?;
    return if !$found || ( $found < 0 && $!{EINTR} );
    undef $child;
    die "lost daemon child\n" if $found < 0;
    return $status;
}

END {
    if ( defined $child && $child > 0 && $$ == $parent ) {

        # Reaping must not replace the driver's original failure.
        my $incoming = $?;
        local $? = $incoming;
        kill 'KILL', $child;
        my $limit = now() + 10;
        while ( now() < $limit ) {
            my $found = waitpid( $child, POSIX::WNOHANG() );
            last if $found > 0 || ( $found < 0 && !$!{EINTR} );
            Time::HiRes::sleep(0.05);
        }
    }
}

sub launch {
    my ( $phase, $program ) = @_;
    $program //= $binary;
    die "overlapping daemon child\n" if defined $child;
    my $log       = "$root/$phase.log";
    my $directory = $phase eq 'unsafe' ? "$root/unsafe" : $data;
    $child = fork();
    die "cannot fork daemon\n" unless defined $child;
    return $log if $child;

    chdir $root or POSIX::_exit(126);
    open STDIN,  '<', '/dev/null'           or POSIX::_exit(126);
    open STDOUT, '>', '/dev/null'           or POSIX::_exit(126);
    open STDERR, '>', "$root/$phase.stderr" or POSIX::_exit(126);
    my @args = (
        '--foreground',                '--unix.handle_sigtstp',
        "--datadir=$directory",        "--pidfile=$pidfile",
        '--log=file',                  "--logfile=$log",
        '--loglevel=info',             '--address4=127.0.0.1',
        '--notransit',                 '--reseed.disable=true',
        '--nettime.enabled=false',     '--upnp.enabled=false',
        '--addressbook.enabled=false', '--tui.enabled=false',
        '--sam.enabled=false',         '--httpproxy.enabled=false',
        '--socksproxy.enabled=false'
    );

    # A failed exec must not run the parent directory cleanup.
    return ( ( exec {$program} $program, @args ) || POSIX::_exit(127) );
}

sub read_private {
    my ( $path, $limit ) = @_;
    sysopen my $file, $path,
      O_RDONLY | Fcntl::O_NOFOLLOW() | Fcntl::O_NONBLOCK()
      or die "cannot open private file\n";
    die "unsafe private file\n" unless -f $file && -o _;
    die "unsafe private file mode\n" if ( stat $file )[2] & oct('077');
    my $bytes = q{};
    while ( length $bytes <= $limit ) {
        my $count = sysread $file, $bytes, 8192, length $bytes;
        die "cannot read private file\n" unless defined $count;
        last if !$count;
    }
    close $file or die "cannot close private file\n";
    die "private file too large\n" if length $bytes > $limit;
    return $bytes;
}

sub identity {
    my $keys = read_private( "$data/router.keys", 64 * 1024 );
    die "missing identity\n" unless length $keys;
    return sha256($keys);
}

sub await_exit {
    my ( $phase, $budget ) = @_;
    my $limit = now() + ( $budget // 60 );
    while ( now() < $limit ) {
        die "recovery interrupted\n" if $interrupted;
        my $status = poll_exit();
        return $status if defined $status;
        Time::HiRes::sleep(0.1);
    }
    die "$phase exit deadline exceeded\n";
}

sub signal_child {
    my ($signal) = @_;
    die "unexpected daemon exit before $signal\n" if defined poll_exit();
    kill( $signal, $child ) == 1 or die "cannot deliver $signal\n";
    return;
}

# Log writes are asynchronous. A rotation notice may land on either
# descriptor. The next signal must appear in the replacement log.
sub await_marker {
    my ( $marker, @paths ) = @_;
    my $limit = now() + 30;
    while ( now() < $limit ) {
        die "recovery interrupted\n"                  if $interrupted;
        die "unexpected daemon exit before $marker\n" if defined poll_exit();
        for my $path (@paths) {
            next unless -f $path;
            return
              if index( read_private( $path, $log_limit ), "Daemon: $marker" )
              >= 0;
        }
        Time::HiRes::sleep(0.1);
    }
    die "deadline exceeded for $marker\n";
}

sub check_pid {
    my ($expected) = @_;
    die "wrong PID record\n"
      unless read_private( $pidfile, 32 ) eq "$expected\n";
    return;
}

sub exercise_signals {
    my ($log) = @_;
    signal_child('HUP');
    await_marker( 'Got SIGHUP,', $log );
    rename $log, "$log.old" or die "cannot rotate daemon log\n";
    signal_child('USR1');
    await_marker( 'Got SIGUSR1,', "$log.old", $log );
    for my $signal (qw(TSTP CONT)) {
        signal_child($signal);
        await_marker( "Got SIG$signal,", $log );
    }
    check_pid($child);
    return;
}

sub soak {
    my ($log) = @_;
    my $limit = now() + $seconds;
    while ( now() < $limit ) {
        die "recovery interrupted\n"      if $interrupted;
        die "daemon exited during soak\n" if defined poll_exit();
        check_pid($child);
        my $length = -s $log;
        die "unexpected log growth\n"
          if !defined $length || $length > $log_limit;
        sleep 1;
    }
    return;
}

# Keep the originals outside the daemon data directory during each
# negative control. Even the link points to a separate disposable copy.
sub write_fixture {
    my ( $path, $bytes ) = @_;
    sysopen my $file, $path, O_WRONLY | O_CREAT | O_EXCL | Fcntl::O_NOFOLLOW(),
      0600
      or die "cannot create private fixture\n";
    my $count = syswrite $file, $bytes;
    die "short fixture write\n"
      unless defined $count && $count == length $bytes;
    close $file or die "cannot close private fixture\n";
    return;
}

sub fingerprint {
    my ($path) = @_;
    my $bytes = read_private( $path, 64 * 1024 );
    die "empty persistence fixture\n" unless length $bytes;
    return sha256($bytes);
}

sub check_snapshot {
    my ( $snapshot, $skip ) = @_;
    for my $file ( keys %{$snapshot} ) {
        next if defined $skip && $file eq $skip;
        die "unexpected persistence change\n"
          unless fingerprint("$data/$file") eq $snapshot->{$file};
    }
    return;
}

sub damaged_bytes {
    my ( $damage, $bytes ) = @_;
    die "insufficient fixture bytes\n" if length $bytes < 2;
    return substr( $bytes, 0, -1 )     if $damage eq 'short';
    return $bytes . "\x00"             if $damage eq 'extra';

    # Flip only the first public-key byte, preserving the layout.
    return chr( ord($bytes) ^ 1 ) . substr( $bytes, 1 )
      if $damage eq 'mismatch';
    die "unknown key fixture\n";
}

sub prepare_key_fixture {
    my ( $damage, $path, $saved, $alias ) = @_;
    return if $damage eq 'missing';
    my $bytes = read_private( $saved, 64 * 1024 );
    if ( $damage eq 'link' ) {
        write_fixture( $alias, $bytes );
        symlink $alias, $path or die "cannot create key alias\n";
        return $bytes;
    }
    my $damaged = damaged_bytes( $damage, $bytes );
    write_fixture( $path, $damaged );
    return $damaged;
}

sub fixture_intact {
    my ( $damage, $path, $alias, $expected ) = @_;
    return !-e $path && !-l $path if $damage eq 'missing';
    if ( $damage eq 'link' ) {
        my $target = readlink $path;
        my $matches =
             defined $target
          && $target eq $alias
          && read_private( $alias, 64 * 1024 ) eq $expected;
        unlink $alias or die "cannot remove disposable target\n";
        return $matches;
    }
    return read_private( $path, 64 * 1024 ) eq $expected;
}

sub reject_key {
    my ( $snapshot, $phase, $file, $damage ) = @_;
    my $path  = "$data/$file";
    my $saved = "$root/$phase.original";
    my $alias = "$root/$phase.target";
    rename $path, $saved or die "cannot reserve original key\n";
    my $expected = prepare_key_fixture( $damage, $path, $saved, $alias );

    # The missing-key case must retain an existing RouterInfo. Check
    # every unaffected file before launch and after the child exits.
    check_snapshot( $snapshot, $file );
    launch($phase);
    my $status = await_exit( $phase, 30 );
    my $intact = fixture_intact( $damage, $path, $alias, $expected );

    # Rename replaces the link itself or the damaged regular file.
    rename $saved, $path or die "cannot restore original key\n";
    check_snapshot($snapshot);
    die "$phase did not reject safely\n"
      if $status != ( 1 << 8 ) || !$intact || -e $pidfile || -l $pidfile;
    return;
}

# Distinguish the intended rejection from a bad CLI or startup error.
sub require_refusal {
    my ( $phase, $budget, $message ) = @_;
    launch($phase);
    die "$phase did not refuse startup\n"
      if await_exit( $phase, $budget ) != ( 1 << 8 );
    my $diagnostic = read_private( "$root/$phase.stderr", $log_limit );
    die "$phase rejection reason missing\n"
      if index( $diagnostic, $message ) < 0;
    return;
}

sub check_pid_alias {
    my $guard = "$root/guard";
    write_fixture( $guard, "untouched\n" );
    link $guard, $pidfile or die "cannot create PID hard link\n";
    mkdir "$root/unsafe", 0700 or die "cannot create PID fixture directory\n";
    require_refusal( 'unsafe', 60, 'i2pd: Unsafe pid file' );
    die "damaged PID alias\n"
      unless read_private( $guard, 32 ) eq "untouched\n"
      && ( stat $guard )[3] == 2
      && ( stat $guard )[1] == ( stat $pidfile )[1];
    unlink $pidfile or die "cannot release PID hard link\n";
    return;
}

# Hold the guard across the entire refused launch, including waitpid.
# A competing PID path must not allow a second identity writer.
sub check_directory_guard {
    my $keys = "$data/router.keys";
    die "first startup already has an identity\n" if -e $keys || -l $keys;
    sysopen my $owner, "$data/i2pd.lock", O_WRONLY | O_CREAT | O_EXCL, 0600
      or die "cannot create directory guard\n";
    flock $owner, LOCK_EX | LOCK_NB or die "cannot acquire directory guard\n";
    require_refusal( 'occupied', 30,
        'Daemon: Data directory lock unavailable' );
    die "directory contention did not block initialization\n"
      if -e $keys || -l $keys || -e $pidfile || -l $pidfile
      || -e "$data/destinations" || -e "$data/tags";
    close $owner or die "cannot release directory guard\n";
    return;
}

sub check_log_alias {
    my $guard = "$root/private-log-guard";
    my $alias = "$root/alias.log";
    write_fixture( $guard, "unchanged\n" );
    link $guard, $alias or die "cannot create log hard link\n";
    require_refusal( 'alias', 30, 'Daemon: Cannot open private log file' );
    if (   read_private( $guard, 32 ) ne "unchanged\n"
        || ( stat $guard )[3] != 2
        || ( stat $guard )[1] != ( stat $alias )[1]
        || -e "$data/router.keys"
        || -e $pidfile )
    {
        die "damaged log alias or unexpected identity\n";
    }
    die "log refusal disclosed the configured log path\n"
      if index( read_private( "$root/alias.stderr", $log_limit ), $alias ) >= 0;
    unlink $alias or die "cannot release log hard link\n";
    return;
}

sub start_ready {
    my ( $phase, $program ) = @_;
    my $log = launch( $phase, $program );
    await_marker( 'Startup complete', $log );
    check_pid($child);
    return $log;
}

sub shutdown_cleanly {
    my ($phase) = @_;
    signal_child('TERM');
    die "$phase shutdown failed\n"      if await_exit($phase) != 0;
    die "$phase PID file left behind\n" if -e $pidfile || -l $pidfile;
    return;
}

sub exercise_crash_recovery {
    my $initial_log = start_ready('first');
    sysopen my $contender, "$data/i2pd.lock", O_WRONLY | Fcntl::O_NOFOLLOW()
      or die "cannot inspect directory guard\n";
    die "daemon lost directory ownership\n"
      if flock $contender, LOCK_EX | LOCK_NB;
    die "unexpected directory lock failure\n" unless $!{EWOULDBLOCK};
    close $contender or die "cannot close directory contender\n";
    my $original = identity();
    soak($initial_log);

    # A live process can have a wedged event loop after the hold.
    exercise_signals($initial_log);
    my $stale = $child;
    signal_child('KILL');
    die "wrong crash status\n" unless await_exit('crash') == POSIX::SIGKILL();
    check_pid($stale);

    my $recovery_log = start_ready('recovery');
    die "router identity changed on restart\n" unless identity() eq $original;
    exercise_signals($recovery_log);
    shutdown_cleanly('shutdown');
    die "router identity changed on shutdown\n" unless identity() eq $original;
    return;
}

sub exercise_key_refusals {
    my %snapshot = map { $_ => fingerprint("$data/$_") }
      qw(router.info router.keys ntcp2.keys ssu2.keys);
    for my $damage (qw(short extra missing link)) {
        reject_key( \%snapshot, "router-$damage", 'router.keys', $damage );
    }
    for my $transport (qw(ntcp2 ssu2)) {
        reject_key( \%snapshot, "$transport-short", "$transport.keys",
            'short' );
        reject_key( \%snapshot, "$transport-mismatch", "$transport.keys",
            'mismatch' );
    }

    start_ready('restored');
    check_snapshot( \%snapshot, 'router.info' );
    shutdown_cleanly('restored');
    check_snapshot( \%snapshot, 'router.info' );
    return;
}

sub exercise_upgrade {

    # Keep the clean-install and damaged-key controls independent.
    $data = "$root/upgrade";
    mkdir $data, 0700 or die "cannot create upgrade directory\n";
    write_fixture( "$data/i2pd.conf",
        "# Preserve operator settings\nbandwidth = 137\n" );
    my %snapshot     = ( 'i2pd.conf' => fingerprint("$data/i2pd.conf") );
    my $baseline_log = start_ready( 'baseline', $previous );
    await_marker( 'Bandwidth set to 137 KBps', $baseline_log );
    shutdown_cleanly('baseline');

    for my $file (qw(router.keys ntcp2.keys ssu2.keys)) {
        $snapshot{$file} = fingerprint("$data/$file");
    }
    check_snapshot( \%snapshot );
    for my $phase (qw(upgrade upgraded-restart)) {
        my $log = start_ready($phase);
        await_marker( 'Bandwidth set to 137 KBps', $log );
        check_snapshot( \%snapshot );
        shutdown_cleanly($phase);
        check_snapshot( \%snapshot );
    }
    print "daemon upgrade passed\n" or die "cannot report upgrade\n";
    return;
}

check_pid_alias();
check_directory_guard();
check_log_alias();
exercise_crash_recovery();
exercise_key_refusals();
exercise_upgrade() if defined $previous;
print "daemon recovery passed ($seconds seconds)\n"
  or die "cannot report recovery\n";
