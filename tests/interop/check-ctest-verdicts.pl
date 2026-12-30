#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check selected CTest verdicts.
#
# Verdict guard for the manual Java interoperability and Unix jobs. It fails
# unless the JUnit XML contains exactly the named testcases. The Unix
# jobs also require an explicit run status and export only fixed fields.
use 5.016;
use strict;
use warnings;

# One inventory drives CTest selection, guest verdicts and the host
# artifact writer. None of the three accepts names from test output.
sub unix_tests {
    my ($system) = @_;
    die "invalid Unix system\n"
      unless @_ == 1 && $system =~ /\A(?:FreeBSD|NetBSD|Darwin)\z/x;
    my @tests = qw(
      test-unix-port-policy test-unix-peer test-unix-interfaces
      test-tunnel-storage-scan test-tunnel-config-input
      test-privsep-protocol test-privsep-credentials
      test-datastorage-protocol test-netdb-persistence test-routerinfo-update-transaction
      test-i2pcontrol-socket test-tui-ipc-regression test-tui-pty test-tui-preference-store
      test-tui-line-editor test-tui-workspace test-tui-console test-tui-navigation
      test-tui-snapshot-channel
      test-irc-protocol test-irc-session test-irc-isolated test-irc-tunnel test-irc-workspace
      test-mail test-mail-workspace test-mail-imap test-mail-pgp-mime unix-services-static
    );
    push @tests, 'test-freebsd-capsicum' if $system eq 'FreeBSD';
    return @tests;
}

sub parse_arguments {
    my @arguments = @_;
    if ( @arguments && $arguments[0] eq '--unix-tests' ) {
        shift @arguments;
        print "$_\n" for unix_tests(@arguments);
        exit 0;
    }
    my $public = @arguments && $arguments[0] eq '--summary-junit';
    shift @arguments if $public;
    if ( @arguments < 2 ) {
        die "usage: check-ctest-verdicts.pl [--summary-junit] REPORT.xml TEST_NAME...\n";
    }
    my $report = shift @arguments;
    if ( $public && @arguments && $arguments[0] eq '--unix-tests' ) {
        shift @arguments;
        @arguments = unix_tests(@arguments);
    }
    my %expected;
    for my $name (@arguments) {
        if (   $expected{$name}++
            || ( $public && $name ne 'unix-services-static'
                && $name !~ /\A test- [a-z0-9-]+ \z/x ) )
        {
            die "invalid expected testcase\n";
        }
    }
    return ( $public, $report, \@arguments, \%expected );
}

sub parse_suite {
    my ( $xml, $public, $expected_count ) = @_;
    my @errors;
    # CTest emits one suite with consecutive testcase records. Do not skip
    # past malformed records or accept a prefix left by an interrupted job.
    my $declaration = qr{ (?: <\?xml \b [^>]* \?> \s* )? }x;
    my $suite_start = qr{ \A \s* $declaration <testsuite \b ([^>]*) > }x;
    my ( $suite, $cases ) = $xml =~ m{ $suite_start (.*?) </testsuite> \s* \z }sx;
    if ( !defined $cases ) {
        push @errors, 'incomplete CTest suite';
        $cases = q{};
    }
    elsif ($public) {
        my @counts = $suite =~ /\stests="([^"]*)"/gx;
        push @errors, 'incorrect CTest case count'
          if @counts && ( @counts != 1 || $counts[0] ne $expected_count );
        my $counters = qr/(?:failures|errors|disabled|skipped)/x;
        push @errors, 'unsuccessful CTest suite'
          if $suite =~ /\s$counters="(?!0")[^"]*"/x;
    }
    return ( \@errors, $cases );
}

sub validate_cases {
    my ( $cases, $public, $expected ) = @_;
    my %seen;
    my %unsuccessful;
    my @errors;
    my $case_start = qr{ \G \s* <testcase (?=\s) }x;
    while ( $cases =~ m{ $case_start ([^<>]*?) (?: /> | > (.*?) </testcase> ) }sgcx ) {
        my ( $attrs, $body ) = ( $1, defined $2 ? $2 : '' );
        my @names = $attrs =~ /\sname="([^"]*)"/gx;
        if ( @names != 1 || !exists $expected->{ $names[0] } ) {
            push @errors, 'unexpected or unnamed testcase';
            next;
        }
        my $name = $names[0];
        if ( $seen{$name}++ ) {
            push @errors, "duplicate testcase $name";
            $unsuccessful{$name} = 1;
            next;
        }
        my $previous = scalar @errors;
        my @statuses = $attrs =~ /\sstatus="([^"]*)"/gx;
        push @errors, "$name did not run"
          if @statuses ? @statuses != 1 || $statuses[0] ne 'run' : $public;
        push @errors, "$name contains an invalid or unsuccessful verdict"
          if $body =~ m{ <(?:testcase|failure|error|skipped)\b }x;
        push @errors, "$name is disabled" if $attrs =~ /\bdisabled="(?:true|1)"/x;
        $unsuccessful{$name} = 1 if @errors != $previous;
    }
    push @errors, 'unrecognized CTest record' unless $cases =~ /\G\s*\z/gcx;
    return ( \@errors, \%seen, \%unsuccessful );
}

sub collect_verdicts {
    my ( $public, $report, $names, $expected ) = @_;
    open my $input, '<:raw', $report
      or die "cannot open $report: $!\n";
    my $xml = do { local $/ = undef; <$input> } // q{};
    close $input or die "cannot close $report: $!\n";
    my ( $suite_errors, $cases ) =
      parse_suite( $xml, $public, scalar @{$names} );
    my @errors = @{$suite_errors};
    my ( $case_errors, $seen, $unsuccessful ) =
      validate_cases( $cases, $public, $expected );
    push @errors, @{$case_errors};
    for my $expected_name ( @{$names} ) {
        next if $seen->{$expected_name};
        push @errors, "missing testcase $expected_name";
        $unsuccessful->{$expected_name} = 1;
    }
    return ( \@errors, $unsuccessful );
}

sub emit_summary {
    my ( $names, $errors, $unsuccessful ) = @_;
    # Export only fixed, allowlisted names and verdicts. Never include a
    # path, case body, captured stdout or diagnostic supplied by a test.
    my $violations = scalar keys %{$unsuccessful};
    my $inconsistent = @{$errors} && !$violations;
    my $count = scalar @{$names};
    if ($inconsistent) {
        ++$count;
        ++$violations;
    }
    print qq{<testsuite name="native" tests="$count" failures="$violations">\n};
    for my $name ( @{$names} ) {
        my $status = $unsuccessful->{$name} ? 'fail' : 'run';
        print qq{  <testcase name="$name" status="$status">};
        print q{<failure message="required verdict unavailable"/>}
          if $unsuccessful->{$name};
        print "</testcase>\n";
    }
    print qq{  <testcase name="case-list"><failure message="unexpected testcase"/></testcase>\n}
      if $inconsistent;
    print "</testsuite>\n";
    return;
}

my ( $public, $report, $names, $expected ) = parse_arguments(@ARGV);
my ( $errors, $unsuccessful ) =
  collect_verdicts( $public, $report, $names, $expected );
if ($public) {
    emit_summary( $names, $errors, $unsuccessful );
}
if (@{$errors}) {
    print STDERR "CTest verdict failures:\n";
    print STDERR "  $_\n" for @{$errors};
    exit 1;
}
print scalar( @{$names} ) . " CTest verdicts passed\n" unless $public;
exit 0;

__END__

=head1 NAME

check-ctest-verdicts.pl - require exact successful CTest cases

=head1 SYNOPSIS

    perl tests/interop/check-ctest-verdicts.pl REPORT.xml NAME...
    perl tests/interop/check-ctest-verdicts.pl --summary-junit REPORT.xml test-name...
    perl tests/interop/check-ctest-verdicts.pl --unix-tests FreeBSD
    perl tests/interop/check-ctest-verdicts.pl --summary-junit REPORT.xml --unix-tests FreeBSD

=head1 CONTRACT

The XML report must contain exactly the named testcases. Each testcase
must have C<status="run"> when that attribute is present and must not
contain a C<failure>, C<error> or C<skipped> element. Duplicate,
unexpected, missing or failed cases exit 1. The script reads only the
supplied report and never invokes CTest or a compiler.

The summary option requires an explicit run status for each expected
test. It emits JUnit with only the requested ASCII test names and an
aggregate case for an otherwise unexplained inventory mismatch. The
C<--unix-tests> option selects the fixed FreeBSD, NetBSD or Darwin
inventory. Alone, it prints one name per line for CTest. Both the guest
and the uploading host regenerate the summary against this inventory.
Keep the original report in the disposable test directory.

=cut
