#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Drive native BitTorrent sessions over the actual Unix TUI endpoint.
# Only the seeder gets fixture data. Verify each peer's final files against
# the independent counter stream, including both shared file boundaries.
package Openi2pd::SnarkExchange;

use 5.016;
use strict;
use warnings;
use Digest::SHA qw(sha1 sha1_hex sha256_hex);
use Fcntl qw(O_CREAT O_EXCL O_RDONLY O_RDWR O_WRONLY SEEK_SET);
use File::Basename qw(dirname);
use lib dirname(__FILE__) . '/../lib';
use Openi2pd::InteropIsolation ();
use POSIX ();
use Socket ();
use Time::HiRes ();

my $payload_bytes = 8 * 1024 * 1024 + 37;
my $phase = 'isolation';
my ( $work, $lab, $roles, $native_pid, $java_pid, $tracker );
my ( $deadline, $overall );
my %tunnel;

sub now {
    return Time::HiRes::clock_gettime( Time::HiRes::CLOCK_MONOTONIC() );
}

sub stage {
    my ( $name, $seconds ) = @_;
    # Do not let a slow file comparison carry over into a fresh budget.
    remaining() if defined $deadline;
    $phase    = $name;
    $deadline = now() + $seconds;
    $deadline = $overall if $deadline > $overall;
    return;
}

sub remaining {
    die "Snark deadline during $phase\n" if now() >= $deadline;
    die "Snark child exited during $phase\n"
      unless kill( 0, $native_pid ) && kill( 0, $java_pid );
    return;
}

sub await {
    my ($ready) = @_;
    while (1) {
        remaining();
        my $result = $ready->();
        if ($result) {
            remaining();
            return $result;
        }
        Time::HiRes::sleep(0.25);
    }
    return;
}

sub private_directory {
    my ($dir) = @_;
    my @stat = lstat $dir;
    if ( !@stat || !-d _ || $stat[4] != $> || ( $stat[2] & oct('0077') ) ) {
        die "unsafe Snark job directory\n";
    }
    return;
}

sub read_bytes {
    my ( $path, $max ) = @_;
    sysopen my $file, $path, O_RDONLY | Fcntl::O_NOFOLLOW() | Fcntl::O_NONBLOCK()
      or die "missing Snark file during $phase\n";
    my @stat = stat $file;
    if ( !@stat || !-f $file || $stat[3] != 1 || $stat[4] != $>
        || $stat[7] > $max )
    {
        die "unsafe Snark file during $phase\n";
    }
    my $data = q{};
    while ( length $data <= $stat[7] ) {
        my $request = $stat[7] + 1 - length $data;
        $request = 65_536 if $request > 65_536;
        my $count = sysread $file, $data, $request, length $data;
        die "Snark read failed during $phase\n" unless defined $count;
        last unless $count;
    }
    close $file or die "Snark close failed during $phase\n";
    die "Snark length changed during $phase\n" unless length($data) == $stat[7];
    return $data;
}

sub write_all {
    my ( $handle, $bytes ) = @_;
    my $offset = 0;
    while ( $offset < length $bytes ) {
        my $count = syswrite $handle, $bytes, length($bytes) - $offset, $offset;
        die "Snark write failed during $phase\n" unless $count;
        $offset += $count;
    }
    return;
}

sub publish {
    my ( $name, $bytes ) = @_;
    my $path = "$lab/$name";
    die "reused Snark fixture during $phase\n" if -e $path || -l $path;
    sysopen my $file, "$path.new", O_WRONLY | O_CREAT | O_EXCL, oct('0600')
      or die "cannot create Snark fixture during $phase\n";
    write_all( $file, $bytes );
    close $file or die "Snark close failed during $phase\n";
    rename "$path.new", $path or die "cannot publish Snark fixture during $phase\n";
    return;
}

sub marker {
    my ( $name, $limit ) = @_;
    await( sub { return -f "$lab/$name"; } );
    my $value = read_bytes( "$lab/$name", $limit || 1 );
    die "invalid Snark marker during $phase\n" unless $limit || $value eq '1';
    return $value;
}

# The live lane runs on Linux x86_64. SO_PEERCRED is missing from some
# versions of the core Socket module. The local ABI uses option number 17
# and a native pid_t, uid_t and gid_t in struct ucred.
sub control_socket {
    my $path = "$work/native/i2pd-tui.sock";
    my @path = lstat $path;
    die "unsafe Snark control socket\n"
      unless @path && -S _ && $path[4] == $> && ( $path[2] & oct('0777') ) == oct('0600');
    socket my $socket, Socket::AF_UNIX(), Socket::SOCK_STREAM(), 0
      or die "Snark control socket unavailable\n";
    connect $socket, Socket::pack_sockaddr_un($path) or die "Snark control connection failed\n";
    my $credentials = getsockopt $socket, Socket::SOL_SOCKET(), 17;
    die "Snark control credentials unavailable\n" unless defined $credentials && length($credentials) == 12;
    my ( $pid, $uid, $gid ) = unpack 'iII', $credentials;
    die "Snark control owner changed\n"
      unless $pid == $native_pid && $uid == $>
      && $gid == $( && $gid == $);
    return $socket;
}

sub control {
    my ($command) = @_;
    die "invalid Snark request\n" if length($command) > 4000 || $command =~ / [^\x20-\x7e] /x;
    remaining();
    local $SIG{ALRM} = sub { die "Snark control timeout during $phase\n"; };
    my $seconds = $deadline - now();
    die "Snark deadline during $phase\n" if $seconds <= 0;
    Time::HiRes::alarm( $seconds < 8 ? $seconds : 8 );
    my $socket = control_socket();
    write_all( $socket, "I2PDTUI/1 $command\n" );
    my $header = q{};
    while ( length $header < 80 ) {
        my $count = sysread $socket, my $byte, 1;
        die "incomplete Snark frame during $phase\n" unless $count;
        $header .= $byte;
        last if $byte eq "\n";
    }
    my ($length) = $header =~ m{ \A I2PDTUI/1[ ]OK[ ]([1-9][0-9]{0,5})\n\z }x;
    if ( !defined $length || $length > 262_144 ) {
        die "invalid Snark frame during $phase\n";
    }
    my $data = q{};
    while ( length $data < $length ) {
        my $count = sysread $socket, $data, $length - length($data), length $data;
        die "incomplete Snark response during $phase\n" unless $count;
    }
    close $socket or die "Snark control close failed\n";
    Time::HiRes::alarm(0);
    remaining();
    die "invalid Snark response during $phase\n" unless $data =~ / \n\z /x;
    my %values;
    for my $line ( split /\n/x, $data ) {
        my ( $key, $value ) = $line =~ / \A ([a-zA-Z0-9.]+) = ([^\r\n]*) \z /x;
        die "invalid Snark field during $phase\n" if !defined $key || exists $values{$key};
        $values{$key} = $value;
    }
    return \%values;
}

sub number {
    my ( $reply, $key ) = @_;
    my $value = $reply->{$key};
    die "missing or invalid Snark counter during $phase\n"
      unless defined $value && $value =~ / \A (?:0|[1-9][0-9]{0,17}) \z /x;
    return 0 + $value;
}

sub command {
    my ( $request, $expected, $id, $reason ) = @_;
    my $reply = control($request);
    die "uncertain Snark command during $phase\n"
      if exists $reply->{'command.unknown'} || exists $reply->{'page.stale'};
    my $result = number( $reply, 'id' );
    if (   ( $reply->{result} // q{} ) ne $expected
        || ( defined $id ? $id != $result : $result <= 0 )
        || ( defined $reason && ( $reply->{message} // q{} ) ne $reason ) )
    {
        die "unexpected Snark command outcome during $phase\n";
    }
    return $result;
}

sub native_sessions {
    my @names;
    push @names, 'seed' if substr( $roles, 0, 1 ) eq 'N';
    push @names, 'sink' if substr( $roles, 1, 1 ) eq 'N';
    await( sub { return -S "$work/native/i2pd-tui.sock"; } );
    my $list = control('TORRENT-TUNNELS');
    die "unexpected native Snark tunnel count\n"
      unless number( $list, 'torrent.tunnels.total' ) == @names && number( $list, 'torrent.tunnels' ) == @names;
    for my $index ( 0 .. $#names ) {
        my $key = "torrent.tunnel.$index";
        my $name = $list->{"$key.name"} // q{};
        die "unexpected native Snark tunnel\n"
          unless $name eq $names[$index] && number( $list, "$key.index" ) == $index;
        $tunnel{$name} = $index;
        await(
            sub {
                my $session = control("TORRENT-SESSION $index");
                return 0 if ( $session->{'session.startupRevision'} // q{} ) eq '0';
                if ( ( $session->{'session.startupRevision'} // q{} )
                        !~ / \A [1-9][0-9]{0,18} \z /x
                    || number( $session, 'session.startupError' )
                    || number( $session, 'session.startupPending' ) )
                {
                    die "invalid native Snark startup state\n";
                }
                return 1;
            }
        );
        die "unexpected native Snark DHT\n" if number( control("TORRENT-DHT $index"), 'dht.supported' );
        command( "TORRENT-ADD-FILE $index $lab/broken.torrent", 'error', 0, 'invalid torrent file' );
        die "native admitted malformed metainfo\n" if number( control("TORRENTS $index"), 'torrent.count' );
    }
    return;
}

sub counter_stream {
    my $data = q{};
    # Each counter fits in 32 bits. Explicit high words keep the stream
    # independent of Perl's native integer size and the host's byte order.
    for ( my $i = 0; length($data) < $payload_bytes; $i += 4096 ) {
        $data .= pack 'N*', map { ( 0, $_ ) } $i .. $i + 4095;
    }
    return substr( $data, 0, $payload_bytes );
}

sub bstring {
    my ($bytes) = @_;
    return length($bytes) . ':' . $bytes;
}

sub fixture {
    my ( $name, $bytes ) = @_;
    my $single = $name eq 'sample.bin';
    my $private = $name eq 'metadata' ? 0 : 1;
    my $piece = $name eq 'bundle' && substr( $roles, 0, 1 ) eq 'J' ? 131_072 : 262_144;
    my @layout = ( [ 'a.bin', 1_048_583 ], [ 'nested/b.bin', 4_194_304 ], [ 'nested/c.bin', $payload_bytes - 5_242_887 ] );
    my $fields = '5:filesl';
    for my $file (@layout) {
        my ( $path, $length ) = @{$file};
        my $components = join q{}, map { bstring($_) } split m{/}x, $path;
        $fields .= 'd6:lengthi' . $length . 'e4:pathl' . $components . 'ee';
    }
    $fields .= 'e';
    if ($single) {
        $fields = '6:lengthi' . $payload_bytes . 'e';
        @layout = ( [ q{}, $payload_bytes ] );
    }
    my $hashes = q{};
    for ( my $offset = 0; $offset < $payload_bytes; $offset += $piece ) {
        $hashes .= sha1( substr( $bytes, $offset, $piece ) );
    }
    my $info = 'd' . $fields . '4:name' . bstring($name) . '12:piece lengthi' . $piece
      . 'e6:pieces' . bstring($hashes) . ( $private ? '7:privatei1e' : q{} ) . 'e';
    return {
        name => $name, info => $info, topic => sha1_hex($info), private => $private,
        files => \@layout, pieces => length($hashes) / 20, piece => $piece,
    };
}

sub seed_files {
    my ( $case, $data ) = @_;
    my $name = $case->{name};
    for my $suffix ( q{}, '.part', '.torrent', '.resume' ) {
        my $path = "$lab/sink/$name$suffix";
        die "receiver already owns Snark data\n" if -e $path || -l $path;
    }
    if ( $name ne 'sample.bin' ) {
        mkdir "$lab/seed/$name" or die "cannot create Snark directory\n";
        mkdir "$lab/seed/$name/nested" or die "cannot create nested Snark directory\n";
    }
    my $offset = 0;
    for my $file ( @{ $case->{files} } ) {
        my ( $path, $length ) = @{$file};
        my $suffix = length $path ? "/$path" : q{};
        publish( "seed/$name$suffix", substr( $data, $offset, $length ) );
        $offset += $length;
    }
    if ( $name ne 'bundle' ) {
        publish( "$name-input.torrent", 'd8:announce' . bstring($tracker) . '4:info' . $case->{info} . 'e' );
    }
    publish( "$name.topic", $case->{topic} );
    marker("$name.armed");
    return;
}

# Both writers can add a creation time or a single tier containing the
# same announce URL. Match the rest byte for byte without decoding paths.
sub verify_metainfo {
    my ( $case, $role ) = @_;
    my $bytes = read_bytes( "$lab/$role/$case->{name}.torrent", 8192 );
    my $url = bstring($tracker);
    my $suffix = '4:info' . $case->{info} . 'e';
    if (   length($bytes) <= length($suffix)
        || substr( $bytes, -length($suffix), length($suffix), q{} ) ne $suffix )
    {
        die "Snark info dictionary mismatch during $phase\n";
    }
    my $announce = qr/\A d8:announce\Q$url\E/x;
    my $announce_list = qr/(?:13:announce-listll\Q$url\Eee)?/x;
    my $creation = qr/(?:13:creation[ ]datei[0-9]{1,12}e)?/x;
    die "Snark metainfo mismatch during $phase\n"
      unless $bytes =~ /$announce $announce_list $creation \z/x;
    return;
}

sub verify_files {
    my ( $case, $role, $data ) = @_;
    verify_metainfo( $case, $role );
    my $offset = 0;
    for my $file ( @{ $case->{files} } ) {
        my ( $path, $length ) = @{$file};
        my $suffix = length $path ? "/$path" : q{};
        my $target = "$lab/$role/$case->{name}$suffix";
        die "unpromoted Snark file during $phase\n" if -e "$target.part" || -l "$target.part";
        my $actual = read_bytes( $target, $length );
        die "Snark payload mismatch during $phase\n" unless $actual eq substr( $data, $offset, $length );
        $offset += $length;
    }
    die "invalid Snark layout\n" unless $offset == $payload_bytes;
    return;
}

sub create_native {
    my ($index) = @_;
    my $before = number( control("TORRENT-SESSION $index"), 'creation.job' );
    command( "TORRENT-CREATE-V1 $index 262144 private 1 0:$tracker bundle", 'ok', 0 );
    return await(
        sub {
            my $session = control("TORRENT-SESSION $index");
            die "unexpected Snark creation job\n" unless number( $session, 'creation.job' ) == $before + 1;
            return 0 if number( $session, 'creation.pending' );
            my $id = number( $session, 'creation.torrentId' );
            die "native Snark creation failed\n" unless $id && number( $session, 'creation.success' ) == 1;
            return $id;
        }
    );
}

sub admit_native {
    my ( $case, $role ) = @_;
    return unless exists $tunnel{$role};
    my $index = $tunnel{$role};
    my $name = $case->{name};
    my $id;
    if ( $role eq 'seed' && $name eq 'bundle' ) {
        $id = create_native($index);
    } elsif ( $role eq 'sink' && $name eq 'metadata' ) {
        my $magnet = "magnet:?xt=urn:btih:$case->{topic}&tr=$tracker";
        $id = command( "TORRENT-ADD-MAGNET $index $magnet", 'ok' );
    } else {
        my $path = $role eq 'seed' ? "$lab/$name-input.torrent" : "$lab/seed/$name.torrent";
        $id = command( "TORRENT-ADD-FILE $index $path", 'ok' );
    }
    $case->{$role} = "$index $id";
    $case->{"$role-id"} = $id;
    return;
}

sub detail {
    my ( $case, $role ) = @_;
    my $row = control("TORRENT-DETAIL $case->{$role}");
    die "changed native Snark transfer during $phase\n"
      unless number( $row, 'detail.id' ) == $case->{"$role-id"}
      && number( $row, 'torrent.tunnel.index' ) == $tunnel{$role}
      && ( $row->{'torrent.tunnel.name'} // q{} ) eq $role
      && lc( $row->{'detail.hash'} // q{} ) eq $case->{topic};
    die "native Snark storage failure during $phase\n"
      if number( $row, 'detail.settingsError' ) || ( $row->{'detail.error'} // 'missing' ) ne q{};
    return $row;
}

sub verified {
    my ( $case, $row ) = @_;
    return number( $row, 'detail.swarmSeed' ) == 1 && number( $row, 'detail.have' ) == $payload_bytes
      && number( $row, 'detail.wanted' ) == $payload_bytes && number( $row, 'detail.total' ) == $payload_bytes
      && number( $row, 'detail.private' ) == $case->{private}
      && !number( $row, 'detail.settingsPending' ) && !number( $row, 'detail.checkActive' );
}

sub hash_native {
    my ( $case, $role, $invalid ) = @_;
    return unless exists $tunnel{$role};
    my $key = $case->{$role};
    my $id  = $case->{"$role-id"};
    my $previous = number( detail( $case, $role ), 'detail.checkJob' );
    command( "TORRENT-RECHECK $key", 'ok', $id );
    await(
        sub {
            my $row = detail( $case, $role );
            return 0 if number( $row, 'detail.checkJob' ) == $previous || number( $row, 'detail.checkActive' )
              || number( $row, 'detail.settingsPending' );
            if (   number( $row, 'detail.checkTotal' ) != $case->{pieces}
                || number( $row, 'detail.checkDone' ) != $case->{pieces}
                || number( $row, 'detail.checkInvalid' ) != $invalid
                || number( $row, 'detail.checkErrors' )
                || $row->{'detail.status'} ne 'stopped' )
            {
                die "native Snark recheck failed\n";
            }
            if ($invalid) {
                die "native Snark kept a damaged piece\n" if number( $row, 'detail.swarmSeed' )
                  || number( $row, 'detail.have' ) != $payload_bytes - $case->{piece};
            } else {
                die "native Snark recheck incomplete\n" unless verified( $case, $row );
            }
            return 1;
        }
    );
    return;
}

sub recheck_native {
    my ( $case, $role ) = @_;
    return unless exists $tunnel{$role};
    my $key = $case->{$role};
    my $id  = $case->{"$role-id"};
    command( "TORRENT-RECHECK $key", 'error', $id, 'pause torrent before recheck' );
    command( "TORRENT-STOP $key", 'ok', $id );
    await(
        sub {
            my $row = detail( $case, $role );
            return $row->{'detail.status'} eq 'stopped' && !number( $row, 'detail.settingsPending' );
        }
    );
    hash_native( $case, $role, 0 );
    return;
}

sub traffic {
    my ( $case, $marker, $up, $down ) = @_;
    my $values = marker( "$case->{name}.$marker", 25 );
    my ( $uploaded, $downloaded ) = $values =~ / \A ([0-9]{1,12}) [ ] ([0-9]{1,12}) \z /x;
    die "invalid Java Snark traffic record\n" unless defined $downloaded;
    my %counts = ( seed => $uploaded, sink => $downloaded );
    my %minimum = ( seed => $up, sink => $down );
    for my $role ( sort keys %tunnel ) {
        die "unexpected Java Snark role\n" if $counts{$role};
        my $field = $role eq 'seed' ? 'detail.uploaded' : 'detail.downloaded';
        my $row = await(
            sub {
                my $current = detail( $case, $role );
                return 0 unless verified( $case, $current ) && $current->{'detail.status'} eq 'seeding';
                return number( $current, $field ) >= $minimum{$role} ? $current : 0;
            }
        );
        $counts{$role} = number( $row, $field );
        if ( $role eq 'seed' && !$case->{private} ) {
            die "native did not serve Snark metadata\n" unless number( $row, 'detail.metadataUploaded' );
        }
    }
    if ( $counts{seed} < $up || $counts{sink} < $down ) {
        die "insufficient Snark traffic\n";
    }
    return @counts{qw(seed sink)};
}

# Alter only a known byte of the verified synthetic receiver in this job.
# Replacing the inode would test stale handles instead of a piece mismatch.
sub damage_shared_piece {
    my ($data) = @_;
    private_directory($_) for ( "$lab/sink", "$lab/sink/bundle", "$lab/sink/bundle/nested" );
    my $first = substr( $data, 1_048_583, 1 );
    my $path  = "$lab/sink/bundle/nested/b.bin";
    sysopen my $file, $path, O_RDWR | Fcntl::O_NOFOLLOW() | Fcntl::O_NONBLOCK()
      or die "cannot open Snark repair fixture\n";
    my @stat = stat $file;
    die "unsafe Snark repair target\n"
      unless @stat && -f $file && $stat[3] == 1 && $stat[4] == $> && $stat[7] == 4_194_304;
    my $byte;
    die "invalid initial Snark repair byte\n" unless sysread( $file, $byte, 1 ) && $byte eq $first;
    sysseek( $file, 0, SEEK_SET ) or die "cannot position Snark repair fixture\n";
    write_all( $file, chr( ord($first) ^ 1 ) );
    close $file or die "cannot close Snark repair fixture\n";
    return;
}

sub repair {
    my ( $case, $data, $up, $down ) = @_;
    stage( 'bundle pause', 180 );
    publish( 'bundle.pause', '1' );
    recheck_native( $case, 'sink' );
    marker('bundle.paused');
    marker('bundle.stopped');
    # A native seed must also observe the stopped receiver's closed stream
    # before the replaced peer reconnects. The Java seed drains its peer
    # list before publishing bundle.paused.
    if ( exists $tunnel{seed} ) {
        await(
            sub {
                my $row = detail( $case, 'seed' );
                return number( $row, 'detail.peers' ) == 0 ? 1 : 0;
            }
        );
    }
    verify_files( $case, 'sink', $data );
    damage_shared_piece($data);
    stage( 'bundle rediscovery', 180 );
    publish( 'bundle.damaged', '1' );
    if ( exists $tunnel{sink} ) {
        hash_native( $case, 'sink', 1 );
        command( "TORRENT-START $case->{sink}", 'ok', $case->{'sink-id'} );
    }
    marker('bundle.rediscovered');
    stage( 'bundle repair', 180 );
    return traffic( $case, 'repaired', $up + $case->{piece}, $down + $case->{piece} );
}

sub observe_metadata {
    my ($case) = @_;
    stage( 'magnet metadata', 180 );
    if ( exists $tunnel{sink} ) {
        await(
            sub {
                my $row = detail( $case, 'sink' );
                return number( $row, 'detail.total' ) == $payload_bytes && !number( $row, 'detail.private' );
            }
        );
    } else {
        my $length = marker( 'metadata.received', 4 );
        die "unexpected Snark metadata length\n" unless $length eq length( $case->{info} );
    }
    await( sub { return -f "$lab/sink/metadata.torrent"; } );
    verify_metainfo( $case, 'sink' );
    return;
}

sub exchange {
    my ( $case, $data ) = @_;
    my $name  = $case->{name};
    my $start = now();
    stage( "$name seed", 200 );
    seed_files( $case, $data );
    admit_native( $case, 'seed' );
    marker("$name.registered");
    if ( exists $tunnel{seed} ) {
        await(
            sub {
                my $row = detail( $case, 'seed' );
                return 0 unless verified( $case, $row ) && $row->{'detail.status'} eq 'seeding';
                if (   number( $row, 'detail.checkDone' ) != $case->{pieces}
                    || number( $row, 'detail.checkInvalid' )
                    || number( $row, 'detail.checkErrors' ) )
                {
                    die "native Snark seed not rechecked\n";
                }
                return 1;
            }
        );
    }
    verify_files( $case, 'seed', $data );
    stage( "$name discovery", 180 );
    publish( "$name.fetch", '1' );
    admit_native( $case, 'sink' );
    marker("$name.discovered");
    observe_metadata($case) if $name eq 'metadata';
    stage( "$name payload", 420 );
    my ( $up, $down ) = traffic( $case, 'traffic', $payload_bytes, $payload_bytes );
    my $repair = 0;
    if ( $name eq 'bundle' ) {
        my $before = $down;
        ( $up, $down ) = repair( $case, $data, $up, $down );
        $repair = $down - $before;
    }
    stage( "$name recheck", 180 );
    publish( "$name.finish", '1' );
    recheck_native( $case, 'sink' );
    recheck_native( $case, 'seed' );
    marker("$name.checked");
    verify_files( $case, $_, $data ) for qw(seed sink);
    remaining();
    my $layout = join q{,}, map { ( $_->[0] || $name ) . q{:} . $_->[1] } @{ $case->{files} };
    printf "SNARK_TRANSFER %s %s topic=%s info=%d files=%s piece=%d checked=%d uploaded=%d downloaded=%d repaired=%d sha256=%s ms=%d\n",
      $roles, $name, $case->{topic}, length( $case->{info} ), $layout, $case->{piece}, $case->{pieces}, $up, $down, $repair,
      sha256_hex($data), int( ( now() - $start ) * 1000 );
    return;
}

sub main {
    my @args = @_;
    Openi2pd::InteropIsolation::require_private_network();
    return if @args == 1 && $args[0] eq '--check-isolation';
    die "invalid Snark invocation\n"
      unless @args == 5 && $args[0] eq '--isolated-netid-42';
    ( $work, $roles, $native_pid, $java_pid ) = @args[ 1 .. 4 ];
    if (   $roles !~ / \A [JN]{2} \z /x
        || $work !~ m{ \A / [^\r\n]+ /openi2pd-snark\.[A-Za-z0-9]{8} \z }x
        || $native_pid !~ / \A [1-9][0-9]{0,8} \z /x
        || $java_pid !~ / \A [1-9][0-9]{0,8} \z /x
        || $native_pid == $java_pid
        || ( POSIX::uname() )[4] ne 'x86_64' )
    {
        die "invalid Snark job\n";
    }
    $lab = "$work/lab";
    private_directory($_) for ( $work, $lab, "$work/native", "$lab/seed", "$lab/sink" );
    $overall = now() + 1400;
    stage( 'session setup', 300 );
    marker('invalid-rejected');
    my $host = marker( 'tracker', 60 );
    die "invalid Snark tracker destination\n" unless $host =~ / \A [a-z2-7]{51} [aq] \.b32\.i2p \z /x;
    $tracker = "http://$host/announce";
    publish( 'broken.torrent', 'd4:infodee' );
    native_sessions();
    my $data = counter_stream();
    for my $name (qw(sample.bin bundle metadata)) {
        exchange( fixture( $name, $data ), $data );
    }
    remaining();
    publish( 'verified', '1' );
    return;
}

main(@ARGV);

__END__

=head1 NAME

snark-exchange.pl - verify an isolated Java and native BitTorrent role pair

=head1 CONTRACT

Only F<snark-exchange.sh> supplies the private directories and live child
identities. C<--check-isolation> checks the namespace before router startup.
The exchange takes an ordered role pair, the native PID and the Java fixture
PID. Failures never print response bodies, destination records or file paths.
The shell checks both router identities after shutdown before reporting success.

=cut
