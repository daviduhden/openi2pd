#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: deterministic accepted-vector status fixture.
#
# Test-only executable for the unexpected-pass checker regression.
# Operands are intentionally ignored; no router or protocol runs here.

use 5.016;
use strict;
use warnings;

# Flush valid output before optional signal death. A caller must reject
# that terminal state even if the buffered result otherwise matches.
local $| = 1;

# In echo mode, report the exact input bytes passed by the runner so a
# regression can prove that hex fixtures were decoded before invocation.
if ( $ENV{OPENI2PD_VECTOR_FIXTURE_ECHO} ) {
    my $path = $ARGV[-1] // '';
    open my $fh, '<:raw', $path or die "open $path: $!\n";
    local $/ = undef;
    my $bytes = <$fh>;
    close $fh;
    $bytes = '' unless defined $bytes;
    print '{"ok":true,"value":{"raw":"', unpack( 'H*', $bytes ), '"}}';
    exit 0;
}

print '{"status":"accepted"}';
kill 'TERM', $$ if $ENV{OPENI2PD_VECTOR_FIXTURE_SIGNAL};
