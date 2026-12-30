#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Reconcile workstream membership with the technical evidence column.
# Free-form task descriptions cannot establish a test result.

use strict;
use warnings;
use 5.016;
use utf8;

use Carp qw(croak);
use Encode qw(decode FB_CROAK);
use File::Spec;
use FindBin qw($Bin);
use Test::More;

my @buckets = qw(
  pending IN_PROGRESS PARTIAL IMPLEMENTED STATICALLY_REVIEWED TESTS_PREPARED
  CI_PENDING CI_FAILED VALIDATED BLOCKED
);
my %coordination = map { $_ => 1 } qw(
  PENDING ANALYZING IN_PROGRESS IMPLEMENTED REVIEWING AWAITING_VALIDATION
  BLOCKED COMPLETED SUPERSEDED
);
my %bucket = map { $_ => $_ } @buckets;
delete $bucket{pending};
for my $state (qw(NOT_EVALUATED PLANNED APPROVED)) {
    $bucket{$state} = 'pending';
}

# Each register has one contiguous table of this width. TASKS also
# includes a narrower table explaining the origin codes.
sub parse_table {
    my ( $filename, $header, $bytes ) = @_;
    my $text = eval { decode( 'UTF-8', $bytes, FB_CROAK ) };
    croak "invalid UTF-8 in $filename" if $@;
    my @columns = split /[ ]\|[ ]/x, $header;
    my $separator = q{|} . ( q{---|} x @columns );
    my $stage = 'before';
    my @rows;
    for my $line ( split /\r?\n/x, $text ) {
        if ( $line eq $header ) {
            croak "repeated table in $filename" if $stage ne 'before';
            $stage = 'separator';
            next;
        }
        if ( $stage eq 'separator' ) {
            croak "invalid separator in $filename" if $line ne $separator;
            $stage = 'rows';
            next;
        }
        $stage = 'after' if $stage eq 'rows' && $line !~ /\S/x;
        my ($body) = $line =~ /\A\h*\|(.*)\|\h*\z/x;
        my @cells = defined $body ? split( /\|/x, $body, -1 ) : ();
        if ( $stage ne 'rows' ) {
            croak "detached row in $filename" if @cells == @columns;
            next;
        }
        croak "invalid row in $filename" if @cells != @columns;
        s/\A\h+|\h+\z//gx for @cells;
        push @rows, \@cells;
    }
    croak "empty table in $filename" if !@rows;
    return \@rows;
}

sub read_table {
    my ( $filename, $header ) = @_;
    my $path = File::Spec->catfile(
        $Bin, qw(.. .. .agents tracking), $filename );
    open my $input, '<:raw', $path or croak "open $filename: $!";
    my $bytes = q{};
    while (1) {
        my $count = read( $input, my $chunk, 65536 );
        croak "read $filename: $!" if !defined $count;
        last if !$count;
        $bytes .= $chunk;
    }
    close $input or croak "close $filename: $!";
    return parse_table( $filename, $header, $bytes );
}

sub task_evidence {
    my ( $tasks, $errors ) = @_;
    my ( %evidence, %declared );
    for my $task_row ( @{$tasks} ) {
        if ( @{$task_row} != 5 || grep { !/\S/x } @{$task_row} ) {
            push @{$errors}, 'missing work package fields';
            next;
        }
        my ( $scope, $status ) = @{$task_row}[ 0, 2 ];
        my ( $id, $origin, $priority, @extra ) = split /[ ]·[ ]/x, $scope, -1;
        if ( @extra || !defined $priority
            || $id !~ /\A[A-Z][A-Z0-9-]*-[0-9]+\z/x
            || $origin !~ /\S/x || $priority !~ /\AP[0-5]\z/x )
        {
            push @{$errors}, 'invalid work package ID, source or priority';
            next;
        }
        if ( $declared{$id}++ ) {
            push @{$errors}, "duplicate work package $id";
            next;
        }
        my ( $phase, $state ) = split /[ ]·[ ]/x, $status, 2;
        if ( !$coordination{$phase} || !defined $state ) {
            push @{$errors}, "invalid coordination status for $id";
            next;
        }
        next if $state eq 'SUPERSEDED' || $state eq 'NOT_APPLICABLE';
        if ( !exists $bucket{$state} ) {
            push @{$errors}, "invalid technical status for $id";
            next;
        }
        $evidence{$id} = $bucket{$state};
    }
    return \%evidence;
}

sub membership_errors {
    my ( $tasks, $matrix ) = @_;
    my ( %areas, %seen );
    my @errors;
    my $evidence = task_evidence( $tasks, \@errors );
    for my $row ( @{$matrix} ) {
        my ( $area, $members, @reported ) = @{$row};
        if ( !defined $members || $area !~ /\S/x || $members !~ /\S/x ) {
            push @errors, 'empty area or membership';
            next;
        }
        push @errors, "duplicate area $area" if $areas{$area}++;
        my ( %ids, %counts );
        for my $id ( split /\s+/x, $members ) {
            if ( !exists $evidence->{$id} ) {
                push @errors, "$area references inactive or unknown $id";
                next;
            }
            if ( $ids{$id}++ ) {
                push @errors, "$area repeats $id";
                next;
            }
            ++$seen{$id};
            ++$counts{ $evidence->{$id} };
        }
        my @expected = ( scalar keys %ids, map { $counts{$_} // 0 } @buckets );
        my $summary = join q{ | }, @expected;
        if ( join( q{ | }, @reported ) ne $summary ) {
            push @errors, "$area counts should be $summary";
        }
    }
    for my $id ( sort keys %{$evidence} ) {
        push @errors, "unmapped work package $id" if !$seen{$id};
    }
    return \@errors;
}

my $sample_header = '| ID | Status | Count |';
my $sample_row    = '| DEMO-1 | PARTIAL | 1 |';
my $sample_table  = "$sample_header\r\n|---|---|---|\r\n$sample_row";
is_deeply(
    parse_table( 'fixture', $sample_header, "| A | B |\n\n$sample_table" ),
    [ [ 'DEMO-1', 'PARTIAL', '1' ] ],
    'a narrower legend and CRLF line endings preserve the data row'
);
for my $case (
    [ "$sample_row\n\n$sample_table",           'detached row' ],
    [ "$sample_table\n\n$sample_row",           'detached row' ],
    [ "$sample_table\n\n$sample_table",         'repeated table' ],
    [ "$sample_header\n|---|---|\n$sample_row", 'invalid separator' ],
    [ "$sample_table\n| A | B | C | |",         'invalid row' ],
    [ "\xFF\n$sample_table",                    'invalid UTF-8' ]
  )
{
    my ( $input, $error ) = @{$case};
    my $accepted = eval {
        parse_table( 'fixture', $sample_header, $input );
        1;
    };
    my $failure = $@;
    ok( !$accepted, "rejects $error" );
    like( $failure, qr/\Q$error\E/x, "rejects $error" );
}

my $active = [
    'DEMO-1 · J G1 · P1', 'team', 'REVIEWING · TESTS_PREPARED',
    'receipt', 'check consumer'
];
my $area = [ 'first', 'DEMO-1', 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0 ];
my $additional = [ @{$area} ];
$additional->[0] = 'second';
is_deeply( membership_errors( [$active], [ $area, $additional ] ),
    [], 'a shared contract can affect several areas' );
like( membership_errors( [$active], [ $area, $area ] )->[0],
    qr/duplicate[ ]area/x, 'an area cannot appear twice' );
like( membership_errors( [$active], [] )->[0],
    qr/unmapped/x, 'an orphaned package is visible' );
like( membership_errors( [ $active, $active ], [$area] )->[0],
    qr/duplicate/x, 'a repeated declaration cannot hide the first task' );
$additional->[1] = 'DEMO-1 DEMO-1';
like( membership_errors( [$active], [$additional] )->[0],
    qr/repeats/x, 'one package cannot inflate an area' );
$additional->[1] = 'DEMO-2';
like( membership_errors( [$active], [$additional] )->[0],
    qr/unknown/x, 'a missing ID cannot disappear into the arithmetic' );
my $wrong = [ @{$area} ];
$wrong->[2] = 2;
like( membership_errors( [$active], [$wrong] )->[0],
    qr/counts/x, 'the total must equal the number of active IDs' );
$wrong->[2]  = 1;
$wrong->[8]  = 0;
$wrong->[11] = 1;
like( membership_errors( [$active], [$wrong] )->[0],
    qr/counts/x, 'prepared cases do not count as validation' );
my $invalid = [ @{$active} ];
$invalid->[0] = 'DEMO-1 ·   · P1';
like( membership_errors( [$invalid], [$area] )->[0],
    qr/source/x, 'a work package needs an origin' );
$invalid->[0] = $active->[0];
$invalid->[2] = 'TESTS_PREPARED · PARTIAL';
like( membership_errors( [$invalid], [$area] )->[0],
    qr/coordination/x, 'the coordination and technical vocabularies differ' );
$invalid->[2] = 'REVIEWING · COMPLETED';
like( membership_errors( [$invalid], [$area] )->[0],
    qr/technical/x, 'completion cannot replace technical evidence' );

# Pin the zero-based column for each state independently of the mapping.
for my $case (
    [ 'NOT_EVALUATED', 3 ], [ 'PLANNED', 3 ], [ 'APPROVED', 3 ],
    [ 'IN_PROGRESS', 4 ], [ 'PARTIAL', 5 ], [ 'IMPLEMENTED', 6 ],
    [ 'STATICALLY_REVIEWED', 7 ], [ 'TESTS_PREPARED', 8 ],
    [ 'CI_PENDING', 9 ], [ 'CI_FAILED', 10 ],
    [ 'VALIDATED', 11 ], [ 'BLOCKED', 12 ]
  )
{
    my ( $state, $column ) = @{$case};
    my $package = [ @{$active} ];
    $package->[2] = "COMPLETED · $state";
    my $row = [ 'first', 'DEMO-1', 1, (0) x 10 ];
    $row->[$column] = 1;
    is_deeply( membership_errors( [$package], [$row] ),
        [], "coordination cannot change the $state count" );
}
for my $state (qw(SUPERSEDED NOT_APPLICABLE)) {
    my $retired = [ @{$active} ];
    $retired->[2] = "COMPLETED · $state";
    is_deeply( membership_errors( [$retired], [] ),
        [], "$state remains in the register without active membership" );
    like( membership_errors( [$retired], [$area] )->[0],
        qr/inactive/x, "$state cannot inflate active membership" );
    like( membership_errors( [ $retired, $active ], [$area] )->[0],
        qr/duplicate/x, "$state retains its original ID" );
}

my $tasks = read_table( 'TASKS.md',
    '| ID · origin · priority | Owner and scope | Coordination · technical | Source evidence and risk | Next step, dependency and acceptance test |'
);
my $matrix = read_table( 'WORKSTREAMS.md',
    '| Area | Work package IDs | Total | Pending | Active | Partial | Implemented | Reviewed | Cases | CI | Failed | Validated | Blocked |'
);
is_deeply( membership_errors( $tasks, $matrix ), [],
    'every active package is counted in the applicable technical column' );
done_testing();

=head1 NAME

test_workstreams.t - check the active work register and its evidence matrix

=head1 SYNOPSIS

    prove -v tests/agent_knowledge_validator/test_workstreams.t

=head1 DESCRIPTION

Read two UTF-8 tracking tables from the source checkout without writing
files. Each table needs a single header, a matching separator and one
contiguous block of rows. Reject detached rows, orphaned or repeated
work packages, stale references and counts in the wrong column.
A work package can affect multiple areas. Technical status alone
determines its contribution to each area. This check makes no
assertion about code or test results.

=head1 DEPENDENCIES

Perl 5.16 and the core Carp, Encode, File::Spec, FindBin and Test::More
modules.

=head1 OUTPUT AND EXIT STATUS

Emit TAP. A malformed table or failed comparison returns a nonzero status.

=cut
