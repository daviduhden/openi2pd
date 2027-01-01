#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check workflows.
#
# Compile-free contract for manual build/test workflows and the manual
# agent-maintenance gate: entry workflows use workflow_dispatch and
# dedicated reusable-*.yml workflows use workflow_call only when called
# manually; secrets: inherit, automatic triggers, continue-on-error and
# executing ctest invocations without -j/--no-tests=error/--output-junit
# fail. It never dispatches, parses YAML with a third-party module or
# runs a workflow.
#

use strict;
use warnings;
use 5.016;

use File::Find ();
use File::Spec;
use FindBin qw($Bin);

{
    my $root = File::Spec->rel2abs(
        File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir ) );
    my $dir = File::Spec->catdir( $root, '.github', 'workflows' );

    opendir my $dh, $dir or die "cannot open $dir: $!\n";
    my @files = sort grep { /\.ya?ml\z/x } readdir $dh;
    closedir $dh;
    die "no workflow files in $dir\n" unless @files;

    my @errors;
    my $checked = 0;
    my %texts;
    my $actions_dir = File::Spec->catdir( $root, '.github', 'actions' );
    for my $file (@files) {
        my $path = File::Spec->catfile( $dir, $file );
        open my $fh, '<', $path or die "cannot read $path: $!\n";
        my $text = do { local $/ = undef; <$fh> };
        close $fh;
        $checked++;
        $texts{$file} = $text;

        ( my $joined = $text ) =~ s/\\\n\s*/ /gx;
        $joined =~ s/`\n\s*/ /gx;
        my @lines = split /\n/x, $joined;
        push @errors, trigger_errors( $file, $text );
        push @errors, execution_errors( $file, \@lines );
        push @errors, secrets_inherit_errors( $file, $text );
        push @errors, workflow_perl_errors( $file, $text );
        push @errors, action_pin_errors( $file, $text );
        push @errors, checkout_credential_errors( $file, $text );
        push @errors, permission_errors( $file, $text );
        push @errors, publish_command_errors( $file, $text );
        push @errors, run_input_interpolation_errors( $file, $text );
        push @errors, workflow_metadata_errors( $file, $text );
        push @errors, openbsd_copyback_errors($text)
          if $file eq 'build-openbsd.yml';
        push @errors, undeclared_input_errors( $file, $text, \@lines );
    }
    my @action_files = action_files($actions_dir);
    for my $path ( sort @action_files ) {
        open my $fh, '<', $path or die "cannot read $path: $!\n";
        my $text = do { local $/ = undef; <$fh> };
        close $fh;

        push @errors, linux_build_action_errors( $path, $text )
          if $path =~ m{[\\/]linux-openssl-build[\\/]action[.]ya?ml\z}x;
        push @errors, action_command_errors( $path, $text );
        push @errors, action_shell_errors( $path, $text );
        push @errors, action_pin_errors( $path, $text );
        push @errors, publish_command_errors( $path, $text );
        push @errors, run_input_interpolation_errors( $path, $text );
    }
    push @errors, openssl_branch_errors( $dir, \%texts, \@files );
    push @errors, crypto_tsan_errors( $root, $actions_dir, \%texts );
    my %blocks_for =
      map { $_ => job_blocks( [ split /\n/x, $texts{$_} ] ) } @files;
    push @errors, reusable_workflow_errors( \%blocks_for, \@files );
    push @errors, split_job_errors( $dir, \@files, \%blocks_for );
    push @errors, supervisor_errors( \%texts, \%blocks_for );
    push @errors, unix_port_workflow_errors( $root, $blocks_for{'build-unix-ports.yml'} )
      if exists $blocks_for{'build-unix-ports.yml'};
    push @errors,
      sanitizer_evidence_errors( $blocks_for{'validation.yml'}{'sanitizers'} )
      if exists $blocks_for{'validation.yml'}{'sanitizers'};
    push @errors, opt_in_errors( \%blocks_for );
    push @errors, static_interop_wiring_errors( \%blocks_for );

    if ( my $android = $blocks_for{'build-android.yml'} ) {
        push @errors, android_ui_errors( $android->{'android-ui'} // '' );
        push @errors, android_signing_errors($android);
    }
    push @errors, android_native_errors( $root, \%blocks_for );
    push @errors, android_java_probe_errors( $texts{'build-android.yml'} )
      if exists $texts{'build-android.yml'};
    push @errors, stage_candidate_errors( $root, $texts{'build-windows.yml'},
        $blocks_for{'build-windows.yml'} // {} );

    # Crash evidence must not collect process memory or argument values.
    # Keep the opt-in debugger command file to this code-location allowlist.
    push @errors, windows_crash_command_errors( $texts{'build-windows.yml'} )
      if exists $texts{'build-windows.yml'};
    push @errors, windows_startup_command_errors( $texts{'build-windows.yml'} )
      if exists $texts{'build-windows.yml'};
    push @errors, windows_startup_probe_errors( $texts{'build-windows.yml'} )
      if exists $texts{'build-windows.yml'};
    push @errors,
      windows_process_wait_errors(
        $texts{'build-windows.yml'},
        'diagnostic',
        q!if (-not $debugger.WaitForExit(20000)) {!,
        q!if (-not $debugger.WaitForExit(120000)) {!,
        q!if (-not $flagProcess.WaitForExit((Remaining-ProbeMilliseconds))) {!,
        q!if (-not $debugger.WaitForExit((Remaining-ProbeMilliseconds))) {!,
q!if (-not $process.WaitForExit(5000)) { throw 'startup probe cleanup deadline' }!
      ) if exists $texts{'build-windows.yml'};
    push @errors,
      security_workflow_errors( $texts{'security.yml'},
        $blocks_for{'security.yml'} );
    push @errors, required_workflow_errors( $dir, \%texts, \%blocks_for );
    push @errors, packaging_contract_errors( \%texts, \%blocks_for );
    push @errors, packaging_workflow_contract_errors( \%texts );
    push @errors, homebrew_formula_contract_errors( \%texts );
    push @errors, packaging_metadata_contract_errors( \%texts );
    push @errors, rpm_contract_errors( \%texts, \%blocks_for );

    if (@errors) {
        print STDERR "$_\n" for @errors;
        exit 1;
    }

    print "workflow-static: $checked workflow(s) and "
      . scalar(@action_files)
      . " action file(s) obey the manual-only trigger policy and fail on empty CTest selections\n";
    exit 0;
}

sub trigger_errors {
    my ( $file, $text ) = @_;
    my @violations;
    my $in_on   = 0;
    my $seen_on = 0;
    my @triggers;

    # Read physical YAML lines before joining shell continuations.
    for my $line ( split /\n/x, $text ) {
        next if $line =~ /^\s*(?:[#]|$)/x;
        if ( $line =~ /^(?:on|'on'|"on")\s*:\s*(.*?)\s*$/x ) {
            my $inline = $1;
            push @violations, "$file: duplicate on: block" if $seen_on;
            $seen_on = 1;
            $in_on   = $inline eq q{};
            next if $in_on;
            $inline =~ s/^\[\s*(.*?)\s*\]$/$1/x;
            push @triggers, split /\s*,\s*/x, $inline;
            next;
        }
        $in_on = 0 if $line =~ /^\S/x;
        next unless $in_on;
        next if $line =~ /^[ ]{4}/x;
        if ( $line =~ /^[ ]{2}([A-Za-z0-9_-]+)\s*:/x ) {
            push @triggers, $1;
        }
        else {
            push @violations, "$file: unsupported trigger syntax";
        }
    }
    return ( @violations, event_errors( $file, \@triggers, $seen_on ) );
}

sub reusable_file {
    my ($file) = @_;
    return $file =~ /\Areusable-[A-Za-z0-9_.-]+\.ya?ml\z/x ? 1 : 0;
}

sub event_errors {
    my ( $file, $events, $seen_on ) = @_;
    my @triggers = @{$events};
    my @violations;
    my %seen;
    my $reusable_file = reusable_file($file);
    if ( !$seen_on ) {
        push @violations, "$file: missing on: block";
    }
    else {
        for my $trigger (@triggers) {
            push @violations, "$file: duplicate trigger '$trigger'"
              if $seen{$trigger}++;
            next if $trigger eq 'workflow_dispatch';
            next if $trigger eq 'workflow_call' && $reusable_file;
            push @violations, "$file: unsupported trigger '$trigger'";
        }
        if ($reusable_file) {
            push @violations,
              "$file: reusable workflow must declare workflow_call"
              unless grep { $_ eq 'workflow_call' } @triggers;
            push @violations,
              "$file: reusable workflow must not declare workflow_dispatch"
              if grep { $_ eq 'workflow_dispatch' } @triggers;
        }
        else {
            push @violations, "$file: workflow_dispatch is not declared"
              unless grep { $_ eq 'workflow_dispatch' } @triggers;
        }
    }
    return @violations;
}

sub secrets_inherit_errors {
    my ( $file, $text ) = @_;
    my @violations;
    ( my $without_comments = $text ) =~ s/^[ \t]*[#].*$//mgx;
    my $key = qr/(?:secrets|'secrets'|"secrets")/x;
    my $scalar = qr/(?:inherit\b|'inherit'|"inherit"|[|>])/x;
    push @violations, "$file: secrets: inherit is forbidden"
      if $without_comments =~ /^\s*$key\s*:\s*$scalar/xm;
    return @violations;
}

sub reusable_workflow_errors {
    my ( $jobs, $files ) = @_;
    my @violations;
    my %called;
    my $prefix = './.github/workflows/';
    for my $caller ( @{$files} ) {
        for my $job ( values %{ $jobs->{$caller} } ) {
            next unless $job =~ /^[ ]{4}uses:[ ]+([^\n]+)/mx;
            my $reference = $1;
            my ($target) = $reference =~ /^\Q$prefix\E([\w.-]+)$/x;
            if (   reusable_file($caller)
                || !defined $target
                || !reusable_file($target)
                || !exists $jobs->{$target} )
            {
                push @violations,
                  "$caller: call must name a local reusable workflow from a manual entry";
                next;
            }
            $called{$target} = 1;
            push @violations,
              "$caller: reusable call must leave the timeout to its runner"
              if $job =~ /^[ ]{4}timeout-minutes:/mx;
        }
    }
    for my $file ( grep { reusable_file($_) } @{$files} ) {
        push @violations,
          "$file: reusable workflow has no manual workflow_dispatch caller"
          unless $called{$file};
    }
    return @violations;
}

sub workflow_perl_errors {
    my ( $file, $text ) = @_;
    my @violations;
    ( my $without_comments = $text ) =~ s/^[ \t]*[#].*$//mgx;
    push @violations,
      "$file: interpreter policy requires Perl, not an alternate runtime"
      if $without_comments =~
      /\b(?:python[0-9.]*|pypy[0-9.]*|setup-python)\b/ix;
    if ( $file eq 'agent-maintenance.yml' || $file eq 'validation.yml' ) {
        my @commands = (
            'prove -v tests/agent_knowledge_validator/test_validator.t',
            'prove -v tests/agent_knowledge_validator/test_workstreams.t',
            'perl scripts/validate-agent-knowledge.pl --scope worktree',
            'perl tools/scripts/check-shell-policy.pl',
            'perl tools/scripts/check-workflows.pl',
            'perl tools/tests/perl-portability.t',
            'perl tools/tests/maintenance-checkers.t',
            'perl tools/scripts/check-doc-links.pl docs',
            'perl tools/scripts/check-doc-nav.pl .',
            'perl tools/scripts/check-doxygen-params.pl',
            'perl tools/scripts/validate-branding.pl',
            'perl tools/tests/validate-branding.t',
            q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-agent-skills.cmake},
            q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-legal-metadata.cmake},
            q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-packaging.cmake}
        );
        if ( $file eq 'validation.yml' ) {
            push @commands,
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-language-modernization.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-control-security.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-control-log-privacy.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-timer-cancellation.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -DBINARY_DIR="$RUNNER_TEMP/timer-contract" -P tests/test-timer-cancellation-contract.cmake},
q{cmake -DSOURCE_DIR="$PWD" -P tests/check-addressbook-rearm-lifetime.cmake},
              'perl tools/tests/cpp-comment-integrity.t',
              q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-i18n.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-tools-inventory.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-security-integration.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-win32-com-contracts.cmake},
              'perl tests/i18n-catalog-fixtures.t',
              q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-upstream-pins.cmake},
              q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-services.cmake},
              q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-build-system.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-selinux-policy.cmake},
              'perl tools/tests/packaging-inventory.t',
              'perl scripts/packaging/check-packaging-inventory.pl',
              'perl android/tools/check-android-locales.pl',
q{perl android/tools/check-android-javadoc.pl --root "$PWD/android"},
              q{perl android/tools/check-android-jni-symbols.pl --root "$PWD"},
              q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-snark-interop.cmake};
        }
        for my $command (@commands) {
            push @violations, "$file: Perl knowledge contract missing: $command"
              if index( $without_comments, $command ) < 0;
        }
    }
    if ( $file eq 'validation.yml' ) {
        # A standalone source check in a different job cannot stand in
        # for the same file in the opt-in Test::More invocation.
        my $jobs = job_blocks( [ split /\n/x, $without_comments ] );
        my $step = indented_named_step( $jobs->{'perl-quality'} // q{},
            'Run Test::More suites' ) // q{};
        $step =~ s/\\\n[ \t]+/ /gx;
        my ($suite) = $step =~ /^[ \t]*prove[ \t]+-v[ \t]+([^|\n]+)/mx;
        for my $case (qw(test_validator.t test_workstreams.t)) {
            my $path = "tests/agent_knowledge_validator/$case";
            push @violations, "$file: Perl quality suite missing: $path"
              unless defined $suite && $suite =~ /(?:\A|\s)\Q$path\E(?:\s|\z)/x;
        }
        for my $command (
            q{while IFS= read -r -d '' file; do},
            q{mapfile -d '' -t perl_files},
            q{git ls-files -z '*.pl' '*.pm' '*.t'}
          )
        {
            push @violations,
              "$file: NUL-delimited Perl inventory missing: $command"
              if index( $without_comments, $command ) < 0;
        }
    }
    return @violations;
}

# New ports publish status and case verdicts. Raw JUnit and build
# directories can contain process output or per-run synthetic material.
sub port_file_contract {
    my ( $root, $name, @markers ) = @_;
    my $path = File::Spec->catfile( $root, split m{/}x, $name );
    open my $input, '<', $path
      or return "Unix port evidence missing $name";
    my $text = do { local $/ = undef; <$input> };
    close $input or return "Unix port evidence unreadable $name";
    $text =~ s/^[ \t]* [#] [^\n]* //mgx;
    $text =~ s/\\\n[ \t]*//gx;
    my @errors;
    for my $marker (@markers) {
        push @errors, "Unix port evidence missing $name / $marker"
          if index( $text, $marker ) < 0;
    }
    if ( $name =~ /action[.]yml\z/x ) {
        my @uploads = $text =~ /^[ ]*uses:[ ]actions\/upload-artifact\@/gmx;
        my @keys = $text =~ /^[ ]*path:/gmx;
        my @paths = $text =~ /^[ ]{8}path:[ ]\|\n((?:[ ]{10}[^\n]*\n)+)/gmx;
        my $allowed = join q{}, map { "          port-reports/$_\n" }
          qw(source.json status.json ctest.xml);
        push @errors, 'Unix port evidence requires the exact upload list'
          unless @uploads == 1 && @keys == 1 && @paths == 1 && $paths[0] eq $allowed;
    }
    if ( $name =~ /[.]sh\z/x ) {
        my @calls = $text =~ /^(ctest[ ]+[^\n]*)$/gmx;
        my $selected = q{ctest --test-dir "$build" -j 1 --no-tests=error }
          . q{--tests-from-file "$work/required-tests" --output-junit "$work/cases.xml" || test_result=$?};
        push @errors, 'Unix port evidence requires the selected CTest command'
          unless @calls == 2 && $calls[0] eq q{ctest --help > "$work/ctest-help"}
          && $calls[1] eq $selected;
    }
    return @errors;
}

sub unix_port_workflow_errors {
    my ( $root, $jobs ) = @_;
    my @errors;
    for my $os (qw(FreeBSD NetBSD Darwin)) {
        my $job = lc $os;
        my $body = $jobs->{$job} // q{};
        $body =~ s/^[ \t]* [#] [^\n]* //mgx;
        push @errors, "Unix port evidence must use the reporting action in $job"
          if $body =~ m{uses:[ ]+actions/upload-artifact}x;
        my @markers = (
            'persist-credentials: false',
            "sh contrib/ci/unix-port-test.sh $os ",
            "if: always()\n        uses: ./.github/actions/report-unix-port"
        );
        if ( $os eq 'Darwin' ) {
            push @markers, 'fail-fast: false', 'runner: [macos-26, macos-26-intel]',
              'macos-26:arm64|macos-26-intel:x86_64',
              'platform: ${{ matrix.runner }}',
              'sh contrib/ci/unix-port-test.sh Darwin "$GITHUB_WORKSPACE/port-results"';
        }
        else {
            push @markers,
              "uses: vmactions/$job-vm@", "custom-shell-name: $job",
              'copyback: true', 'sync: rsync', "shell: $job {0}", 'arch: x86_64',
              q{[ "$(uname -m)" = amd64 ]}, q{tar --exclude=./.git -cf "$archive" .},
              q{su -l openport -c 'cd src && sh contrib/ci/unix-port-test.sh }
              . $os . q{ "$HOME/reports"' </dev/null || status=$?},
              q{su -l openport -c 'cat reports/status.json' > port-results/status.json},
              q{su -l openport -c 'cat reports/ctest.xml' > port-results/ctest.xml},
              q{[ "$status" -eq 0 ] || exit "$status"};
            if ( $os eq 'FreeBSD' ) {
                push @markers, 'fail-fast: false', q{release: ['14.5', '15.2']},
                  'release: ${{ matrix.release }}', 'envs: PORT_RELEASE',
                  '"$PORT_RELEASE"-RELEASE*', 'perl5 git pkgconf',
                  'platform: freebsd-${{ matrix.release }}-amd64';
            }
            else {
                push @markers, q{release: '11.0'}, q{[ "$(uname -r)" = 11.0 ]},
                  'perl git-base pkgconf', 'platform: netbsd-11.0-amd64';
            }
        }
        for my $marker (@markers) {
            push @errors, "Unix port evidence missing $job / $marker"
              if index( $body, $marker ) < 0;
        }
    }
    push @errors, port_file_contract(
        $root, 'contrib/ci/unix-port-test.sh',
        q{[ "$(id -u)" -ne 0 ]}, q{[ "$(uname -s)" = "$1" ]}, 'umask 077',
        'ulimit -c 0', '-DI2PD_EXPERIMENTAL_UNIX=ON', '-DI2PD_SERVICE_MANAGER=none',
        '-DI2PD_APPLICATIONS_REQUIRED=ON', '-DBUILD_TESTING=ON', '-DI2PD_BUILD_MAIL=ON',
        '-DI2PD_BUILD_IRC=ON', '-DI2PD_REQUIRE_PERL=ON', '-DWITH_TORRENTS=ON',
        q{if ! grep -q -e '--tests-from-file' "$work/ctest-help"; then},
        q{DESTDIR="$stage" cmake --install "$build"},
        q{for program in i2pd i2pd-tui i2pd-mail i2pd-irc; do},
        q{test -x "$stage/usr/local/bin/$program"},
        q{test -s "$stage/usr/local/share/man/man1/$program.1"},
        q{perl "$source_tree/tests/interop/check-ctest-verdicts.pl" --unix-tests "$system" > "$work/required-tests"},
        q{perl "$source_tree/tests/interop/check-ctest-verdicts.pl" --summary-junit }
          . q{"$work/cases.xml" --unix-tests "$system" > "$reports/ctest.xml" || verdict_result=$?},
        q{[ "$verdict_result" -eq 0 ] || exit "$verdict_result"},
        q{exit "$test_result"}, 'unset CTEST_OUTPUT_ON_FAILURE', 'phase=complete'
    );
    push @errors, port_file_contract(
        $root, '.github/actions/report-unix-port/action.yml',
        'GITHUB_SHA', 'GITHUB_RUN_ATTEMPT', 'GITHUB_STEP_SUMMARY',
        'JOB_RESULT: ${{ job.status }}', 'success|failure|cancelled) ;;',
        'incoming=port-results', 'report=port-reports', 'mkdir "$report"',
        q{[[ ${BASH_REMATCH[1]} == "$system" ]]},
        q{[[ $(wc -c < "$incoming/ctest.xml") -le 8192 ]]},
        q{perl tests/interop/check-ctest-verdicts.pl --summary-junit }
          . q{"$incoming/ctest.xml" --unix-tests "$system" > "$report/ctest.xml" || verdict_result=$?},
        q{if [[ "$JOB_RESULT" == success ]]; then},
        q{[[ "$phase" == complete && "$result" == 0 && "$verdict_result" == 0 ]]},
        q{!cancelled() && steps.record.outcome == 'success'},
        'name: experimental-${{ inputs.platform }}-${{ github.sha }}-${{ github.run_attempt }}',
        'retention-days: 7', 'if-no-files-found: error'
    );
    return @errors;
}

# OpenBSD steps can also begin with a uses-only YAML item.
sub openbsd_step {
    my ( $text, $name ) = @_;
    my $item = qr/ ^ [ ]{6} - [ ] /mx;
    my ($block) = $text =~ /
        ($item name: [ ] \Q$name\E \n .*?)
        (?= $item (?:name|uses): | \z)
    /sx;
    return $block;
}

# These callers intentionally accept both spaces and tabs before a step.
sub indented_named_step {
    my ( $text, $name ) = @_;
    my $heading = qr/ ^ [ \t]* - [ ] name: /mx;
    my ($block) = $text =~ /
        ($heading [ ] \Q$name\E \n .*?)
        (?= $heading | \z)
    /sx;
    return $block;
}

sub openbsd_dependent_step_errors {
    my ( $without_comments, $file ) = @_;
    my @violations;
    my @openbsd_steps = (
        [
            'Run OpenBSD test suite',        'build_openbsd',
            'ctest --test-dir build-output', 'ctest-openbsd.xml'
        ],
        [
            'Provision OpenBSD credential fixture account',
            'build_openbsd',
            'id: provision_credentials',
            'useradd -d /var/empty'
        ],
        [
            'Run OpenBSD non-root credential checks',
            'provision_credentials',
            'su -s /bin/sh openi2pd-ci',
            'ctest-openbsd-credentials.xml'
        ],
        [
            'Run OpenBSD privileged credential drop check',
            'provision_credentials',
            '--verify-privileged-drop',
            'ctest-openbsd-credential-drop.xml'
        ],
        [
            'Build with the OpenBSD POSIX Make front end',
            'build_openbsd',
            'case "$STRICT_WARNINGS" in',
            'ON|OFF) ;;',
            'make BUILD_DIR=build-make',
            '-DI2PD_WARNINGS_AS_ERRORS=$STRICT_WARNINGS',
            'router > build-make.log 2>&1',
            'exit "$make_status"',
            'test -x build-make/i2pd'
        ]
    );
    for my $step_contract (@openbsd_steps) {
        my ( $name, $dependency, @required ) = @{$step_contract};
        my $step = openbsd_step( $without_comments, $name );
        my $condition =
            'if: ${{ !cancelled() && steps.'
          . $dependency
          . ".outcome == 'success' }}";
        for my $required ( $condition, 'shell: openbsd {0}', @required ) {
            push @violations,
              "$file: OpenBSD failure copyback missing: $name / $required"
              if !defined $step || index( $step, $required ) < 0;
        }
    }
    return @violations;
}

sub openbsd_copyback_errors {
    my ($text) = @_;
    my @violations;
    my $file = 'build-openbsd.yml';
    ( my $without_comments = $text ) =~ s/^[ \t]*[#].*$//mgx;

    # The pinned action throws before its final copyback when its
    # run input fails. Its named rsync shell instead pulls after the
    # command and returns the original command status.
    my $prepare = openbsd_step( $without_comments, 'Prepare OpenBSD VM' );
    my $build   = openbsd_step( $without_comments, 'Build inside OpenBSD' );
    my $upload  = openbsd_step( $without_comments, 'Upload OpenBSD test logs' );
    my $strict_env =
      q{STRICT_WARNINGS: ${{ inputs.warnings_as_errors && 'ON' || 'OFF' }}};
    push @violations,
      "$file: OpenBSD strict-warnings input must be mapped through env"
      if index( $without_comments, $strict_env ) < 0;
    for my $required (
        'uses: vmactions/openbsd-vm@',
        'copyback: true',
        'sync: rsync',
        'custom-shell-name: openbsd',
        "envs: 'STRICT_WARNINGS'"
      )
    {
        push @violations,
          "$file: OpenBSD failure copyback missing: prepare $required"
          if !defined $prepare || index( $prepare, $required ) < 0;
    }
    push @violations,
      "$file: OpenBSD failure copyback forbids the action run input"
      if defined $prepare && $prepare =~ /^[ ]{10}run:/mx;
    for my $required (
        'shell: openbsd {0}',
        'id: build_openbsd',
        'run: |',
        'set -eu',
        'case "$STRICT_WARNINGS" in',
        'ON|OFF) ;;',
        '-DI2PD_WARNINGS_AS_ERRORS="$STRICT_WARNINGS"',
        'cmake --build build-output',
        'build_status=$?',
        'exit "$build_status"'
      )
    {
        push @violations,
          "$file: OpenBSD failure copyback missing: build $required"
          if !defined $build || index( $build, $required ) < 0;
    }
    push @violations,
      "$file: OpenBSD build must not interpolate inputs directly in run"
      if defined $build && $build =~ /\$\{\{[ \t]*inputs\./x;
    push @violations, openbsd_dependent_step_errors( $without_comments, $file );
    my $make_step = openbsd_step( $without_comments,
        'Build with the OpenBSD POSIX Make front end' );
    push @violations,
      "$file: OpenBSD Make step must not interpolate inputs directly in run"
      if defined $make_step && $make_step =~ /\$\{\{[ \t]*inputs\./x;
    for my $required (
        'if: always()',         'uses: actions/upload-artifact@',
        'build-output/Testing', 'configure.log',
        'build.log',            'build-make.log',
        'ctest-openbsd.xml',    'ctest-openbsd-credentials.xml',
        'ctest-openbsd-credential-drop.xml'
      )
    {
        push @violations,
          "$file: OpenBSD failure copyback missing: upload $required"
          if !defined $upload || index( $upload, $required ) < 0;
    }
    return @violations;
}

sub undeclared_input_errors {
    my ( $file, $text, $lines ) = @_;
    my @violations;

    # Every `inputs.NAME` reference must be declared by this workflow's own
    # dispatch or reusable inputs. GitHub evaluates an undeclared input as an
    # empty value instead of failing the dispatch, so a stale reference (the
    # removed `source_docs` gate is the historical example) would silently
    # disable a job or run it unconditionally.
    my $trigger = reusable_file($file) ? 'workflow_call' : 'workflow_dispatch';
    my %declared = map { $_ => 1 } declared_inputs( $lines, $trigger );
    ( my $without_comments = $text ) =~ s/^[ \t]*[#].*$//mgx;
    my %referenced;
    while ( $without_comments =~ /\binputs\.([A-Za-z_][A-Za-z0-9_-]*)/gx ) {
        $referenced{$1} = 1;
    }
    for my $name ( sort keys %referenced ) {
        push @violations,
          "$file: inputs.$name is not declared under $trigger"
          unless $declared{$name};
    }
    return @violations;
}

# Discover every job id so the split-ownership and opt-in-gate checks work
# on real `jobs:` keys rather than any two-space mapping key elsewhere in
# the file (`permissions:` children are the common false positive).
sub job_blocks {
    my ($lines) = @_;
    my ( %blocks, $current, $in_jobs );
    for my $line (@$lines) {
        if ( $line =~ /^jobs:\s*$/x ) {
            $in_jobs = 1;
            next;
        }
        next unless $in_jobs;
        next if $line =~ /^[#]/x;
        if ( $line =~ /^\S/x ) {
            $in_jobs = 0;
            $current = undef;
            next;
        }
        if ( $line =~ /^[ ]{2}([A-Za-z0-9_-]+):\s*$/x ) {
            $current = $1;
            $blocks{$current} = '';
            next;
        }
        $blocks{$current} .= "$line\n" if defined $current;
    }
    return \%blocks;
}

# Restrict declarations to the selected trigger. Job-level maps are
# independent of dispatch inputs and cannot declare another input here.
sub declared_inputs {
    my ( $lines, $trigger ) = @_;
    my ( @names, $in_inputs, $in_trigger );
    for my $line (@$lines) {
        next if $line =~ /^\s*(?:[#]|$)/x;
        if ( !$in_trigger ) {
            $in_trigger = 1 if $line =~ /^[ ]{2}\Q$trigger\E:\s*$/x;
            next;
        }
        last if $line =~ /^[ ]{0,3}\S/x;
        if ( !$in_inputs ) {
            $in_inputs = 1 if $line =~ /^[ ]{4}inputs:\s*$/x;
            next;
        }
        if ( $line =~ /^[ ]{6}([A-Za-z0-9_-]+):/x ) {
            push @names, $1;
            next;
        }
        last if $line =~ /^[ ]{0,5}\S/x;    # dedented out of the inputs map
    }
    return @names;
}

# Composite actions under .github/actions can execute ctest too, so the
# same empty-selection and JUnit contract must cover them; they have no
# trigger block to inspect.
sub action_files {
    my ($actions_dir) = @_;
    my @action_files;
    if ( -d $actions_dir ) {
        File::Find::find(
            {
                no_chdir => 1,
                wanted   => sub {
                    push @action_files, $_
                      if -f $_ && $_ =~ /\.ya?ml\z/x;
                },
            },
            $actions_dir
        );
    }
    return @action_files;
}

sub linux_build_action_errors {
    my ( $path, $text ) = @_;
    my @violations;
    ( my $joined = $text ) =~ s/\\\n\s*/ /gx;
    $joined =~ s/`\n\s*/ /gx;

    # A failed compiler must still leave stderr and probe evidence.
    # Inspect commands and their upload block separately so an unused
    # filename elsewhere cannot satisfy the artifact contract.
    my $active = $joined;
    $active =~ s/^[ \t]*[#].*$//mgx;
    for my $required (
        q{STRICT_WARNINGS: ${{ inputs.warnings_as_errors }}},
        q{case "$STRICT_WARNINGS" in},
        q{ON|OFF)},
        q{-DI2PD_WARNINGS_AS_ERRORS="$STRICT_WARNINGS"}
      )
    {
        push @violations, "$path: strict warnings chain missing: $required"
          if index( $active, $required ) < 0;
    }
    my $input_heading = qr/ ^ [ ]{2} warnings_as_errors: \n /mx;
    my $input_body    = qr/ (?:(?! ^ [ ]{2} [A-Za-z_]+ : ).)*? /msx;
    push @violations, "$path: strict warnings action default must be OFF"
      unless $active =~
      /$input_heading $input_body ^[ ]{4}default:[ ]['"]?OFF['"]?\s*$/msx;
    for my $phase (
        [ 'configure', qr/cmake\s+-S\s+build\s+-B\s+build-output/x ],
        [ 'build',     qr/cmake\s+--build\s+build-output/x ]
      )
    {
        my ( $name, $command ) = @{$phase};
        my $tee_stderr = qr/ [^\n]* 2>&1 \s* \| \s* tee \s+ /x;
        push @violations, "$path: build evidence missing: $name stderr capture"
          unless $active =~
          /$command $tee_stderr (?:"?\$PWD\/)?\Q$name\E[.]log"?(?:\s|$)/x;
    }
    my $build_block =
      indented_named_step( $active, 'Configure and build native targets' );
    push @violations,
      "$path: build evidence missing: pipeline failure propagation"
      unless defined $build_block
      && $build_block =~ /set[ ]-euo[ ]pipefail/x
      && $build_block =~ /^[ ]{6}id:[ ]native_build$/mx;
    my $step_heading = qr/ ^ [ ]{4} - [ ] name: /mx;
    for my $name (
        'Run all CTest targets',
        'Run I2PSnark compatibility regressions',
        'Run client parsing and persistence regressions',
        'Run profile, Android lifecycle and firewall regressions',
        'Verify CTest subsystem labels',
        'Validate Perl and static interoperability fixtures'
      )
    {
        my ($step) =
          $active =~
          /($step_heading [ ] \Q$name\E \n .*?)(?= $step_heading | \z)/sx;
        my $gate =
          q{if: ${{ !cancelled() && steps.native_build.outcome == 'success' }}};
        push @violations, "$path: independent native evidence missing: $name"
          if !defined $step || index( $step, $gate ) < 0;
    }
    my $heading       = qr/ ^ [ \t]* - [ ] name: /mx;
    my $step_body     = qr/ (?:(?! $heading ).) /sx;
    my $artifact_line = qr/ uses: [ ] actions\/upload-artifact [^\n]* \n /x;
    my ($upload_block) =
      $active =~ /($heading [^\n]*\n$step_body*? $artifact_line $step_body*)/sx;
    for my $required (
        'if: always()', 'configure.log',
        'build.log',    'build-output/CMakeFiles/CMakeConfigureLog.yaml'
      )
    {
        push @violations, "$path: build evidence missing: upload $required"
          if !defined $upload_block
          || index( $upload_block, $required ) < 0;
    }
    return @violations;
}

sub action_command_errors {
    my ( $path, $text ) = @_;
    my @violations;
    ( my $joined = $text ) =~ s/\\\n\s*/ /gx;
    $joined =~ s/`\n\s*/ /gx;
    my @lines = split /\n/x, $joined;
    for my $line (@lines) {
        next if $line =~ /^\s*[#]/x;
        push @violations,
          "$path: interpreter policy requires Perl, not an alternate runtime"
          if $line =~ /\b(?:python[0-9.]*|pypy[0-9.]*|setup-python)\b/ix;
    }
    return ( @violations, execution_errors( $path, \@lines ) );
}

# Composite action run steps must name their shell explicitly so they
# cannot depend on an implicit runner default.
sub action_shell_errors {
    my ( $path, $text ) = @_;
    my @violations;
    my @lines = split /\n/x, $text;
    for my $index ( 0 .. $#lines ) {
        my $line = $lines[$index];
        next if $line     =~ /^\s*[#]/x;
        next unless $line =~ /^\s*(?:-\s+)?run:/x;
        my $shell_found = 0;
        for my $previous ( reverse 0 .. $index - 1 ) {
            last if $lines[$previous] =~ /^\s*-\s/x;
            $shell_found = 1
              if $lines[$previous] =~ /^\s+shell:\s*\S/x;
        }
        push @violations,
          "$path: composite action run step must declare an explicit shell"
          unless $shell_found;
    }
    return @violations;
}

sub execution_errors {
    my ( $path, $lines ) = @_;
    my @violations;
    for my $line ( @{$lines} ) {
        next if $line =~ /^\s*[#]/x;
        if ( $line =~ /^\s*(?:-\s+)?continue-on-error\s*:/x ) {
            push @violations, "$path: continue-on-error is forbidden";
        }
        next unless $line =~ / \b ctest \b /x;
        for my $args ( ctest_arguments($line) ) {
            next if grep { $_ eq '-N' || $_ eq '--print-labels' } @{$args};
            push @violations, "$path: ctest invocation lacks --no-tests=error"
              unless grep { $_ eq '--no-tests=error' } @{$args};
            push @violations, "$path: ctest invocation lacks --output-junit"
              unless has_junit_path($args);
            push @violations, "$path: executing ctest invocation lacks -j"
              unless grep {
                     $_ eq '-j'
                  || /^-j[0-9]+$/x
                  || $_ eq '--parallel'
                  || /^--parallel=[0-9]+$/x
              } @{$args};
        }
    }
    return @violations;
}

# Require a path on this command. An empty quoted word or another
# option cannot name a report. Keep spaces inside quoted paths.
sub has_junit_path {
    my ($args) = @_;
    for my $index ( 0 .. ( $#{$args} - 1 ) ) {
        next unless $args->[$index] eq '--output-junit';
        my $path = $args->[ $index + 1 ];
        return 0 if $path eq q{""} || $path eq q{''};
        return 0 if $path =~ /^-/x;

        # Shell redirections such as 2>&1, 1>log, report>log or
        # "report">log are not report paths. Remove quoted spans first
        # so a quoted report name remains legal while an unquoted
        # redirect after it is still refused.
        return 0 if $path        =~ /^[0-9]*[<>]/x;
        ( my $unquoted = $path ) =~ s/ '[^']*' | "(?:\\.|[^"\\])*" //gx;
        return 0 if $unquoted    =~ /[<>]/x;
        return $path             =~ /^ [^<>-] /x;
    }
    return 0;
}

# Keep each invocation's options separate. The supported command
# grammar treats quoted operands as opaque, including regex alternation
# and shell separators in report paths. Never evaluate shell text.
sub ctest_arguments {
    my ($line) = @_;
    my $quoted = qr/ '[^']*' | "(?:\\.|[^"\\])*" /x;
    my $word   = qr/ (?: $quoted | \\. | [^\s;|&'"\\] )+ /x;
    my @commands;
    my $args;
    while ( $line =~ / ($word | [;|&] ) /gx ) {
        my $token = $1;
        last if $token =~ /^ [#] /x;
        if ( $token =~ /^ [;|&] $ /x ) {
            $args = undef;
        }
        elsif ( defined $args ) {
            push @{$args}, $token;
        }
        elsif ( $token =~ m{ (?: ^ | [\\/] ) ctest (?:[.]exe)? $ }x ) {
            $args = [];
            push @commands, $args;
        }
    }
    return @commands;
}

sub openssl_branch_errors {
    my ( $dir, $texts, $files ) = @_;
    my @violations;

    # Regular OpenSSL branch lanes consume bottles. A separate diagnostic
    # builds pinned crypto with TSan; it never replaces those matrix lanes.
    my %branch_formula = (
        'build-linux-openssl3.yml' => 'openssl@3',
        'build-linux-openssl4.yml' => 'openssl@4',
    );
    for my $file ( sort keys %branch_formula ) {
        my $path = File::Spec->catfile( $dir, $file );
        if ( !-f $path ) {
            push @violations, "$file: missing Linux OpenSSL branch workflow";
            next;
        }
        my $text    = $texts->{$file};
        my $formula = $branch_formula{$file};
        my $active  = $text;
        $active =~ s/^[ \t]*[#].*$//mgx;
        my $input_heading = qr/ ^ [ ]{6} warnings_as_errors: \n /mx;
        my $input_body    = qr/ (?:(?! ^ [ ]{6} [A-Za-z_]+ : ).)*? /msx;
        my $boolean_type  = qr/ ^ [ ]{8} type: [ ] boolean \n /mx;
        push @violations,
          "$file: strict warnings dispatch must be boolean default false"
          unless $active =~
/$input_heading $input_body $boolean_type $input_body^[ ]{8}default:[ ]false\s*$/msx;
        push @violations,
          "$file: strict warnings forwarding missing"
          if index(
            $active,
q{warnings_as_errors: ${{ inputs.warnings_as_errors && 'ON' || 'OFF' }}}
          ) < 0;

        if ( index( $text, $formula ) < 0 ) {
            push @violations,
              "$file: does not select the $formula Homebrew bottle";
        }
        if ( $text =~ /openssl\.org\/source|OPENSSL_SHA256|OPENSSL_PIN/x ) {
            push @violations,
"$file: must use the Homebrew $formula bottle, not a source build";
        }
    }
    for my $file ( @{$files} ) {
        next if exists $branch_formula{$file};
        if ( $texts->{$file} =~
            /openssl\.org\/source|OPENSSL_SHA256|OPENSSL_PIN/x )
        {
            push @violations,
"$file: OpenSSL source builds moved to the Homebrew branch workflows";
        }
    }
    return @violations;
}

sub crypto_tsan_errors {
    my ( $root, $actions_dir, $texts ) = @_;
    my @violations;
    my $crypto_diagnostic = $texts->{'crypto-tsan.yml'};
    my $crypto_action_path =
      File::Spec->catfile( $actions_dir, 'tsan-openssl', 'action.yml' );
    open my $crypto_action_file, '<', $crypto_action_path
      or die "cannot read instrumented crypto action: $!\n";
    my $crypto_action = do { local $/ = undef; <$crypto_action_file> };
    close $crypto_action_file;
    if ( defined $crypto_diagnostic ) {
        for my $required (
            'OPENSSL_COMMIT: e6d19b7ea82019f3b12f1dc6c291e4d7bda36e39',
            'https://github.com/openssl/openssl.git',
'test "$(git -C "$diagnostic/source" rev-parse HEAD)" = "$OPENSSL_COMMIT"',
'patch_file="$GITHUB_WORKSPACE/.github/patches/openssl-tsan-compiler-macro.patch"',
            'git apply --check "$patch_file"',
            'git apply "$patch_file"',
            'git diff --binary > "$diagnostic/evidence/openssl-source.patch"',
            'CC=clang CXX=clang++ perl ./Configure',
            '-fsanitize=thread',
            '--prefix="$diagnostic/prefix"',
            '--libdir=lib',
            '-DWITH_THREADSANITIZER=ON',
            '-DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread -Wl,--build-id=sha1"',
            '-DOPENSSL_CRYPTO_LIBRARY="$diagnostic/prefix/lib/libcrypto.so"',
            '-DOPENSSL_SSL_LIBRARY="$diagnostic/prefix/lib/libssl.so"',
            '--target test-clientcontext-registry',
            q{-R '^test-clientcontext-registry$'},
            'ctest --test-dir "$diagnostic/project" -j 1',
            'readelf -n "$image"',
            'sha256sum "$image"',
            'if: always()',
            'staged="$GITHUB_WORKSPACE/crypto-tsan-evidence"',
            'cp -R "$diagnostic/evidence" "$staged/logs"',
            'cp -L "$image" "$staged/images/"',
            'path: crypto-tsan-evidence',
            'if-no-files-found: error'
          )
        {
            push @violations,
              "crypto-tsan.yml: missing instrumented crypto boundary $required"
              if index( $crypto_diagnostic . $crypto_action, $required ) < 0;
        }
        push @violations,
          'crypto-tsan.yml: sanitizer suppressions are forbidden'
          if ( $crypto_diagnostic . $crypto_action ) =~
          /suppressions=|ignore_noninstrumented_modules|halt_on_error=0/x;
    }
    for my $required (
        "if: matrix.name == 'tsan'",
        'uses: ./.github/actions/tsan-openssl',
        'TSAN_OPENSSL_PREFIX: ${{ steps.tsan-crypto.outputs.prefix }}',
        'if [ "$SANITIZER_NAME" = tsan ]; then',
        '"-DOPENSSL_CRYPTO_LIBRARY=$TSAN_OPENSSL_PREFIX/lib/libcrypto.so"',
        '"-DOPENSSL_SSL_LIBRARY=$TSAN_OPENSSL_PREFIX/lib/libssl.so"',
        '"-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -Wl,--build-id=sha1"',
        '"${sanitizer_flags[@]}" "${crypto_flags[@]}"',
        "if: always() && matrix.name == 'tsan'",
        'sanitizer-evidence/openssl/images',
        'sanitizer-linked-libraries.txt'
      )
    {
        push @violations,
          "validation.yml: missing shared TSan crypto boundary $required"
          if index( $texts->{'validation.yml'}, $required ) < 0;
    }
    my $crypto_patch_path = File::Spec->catfile( $root, '.github', 'patches',
        'openssl-tsan-compiler-macro.patch' );
    if ( defined $crypto_diagnostic ) {
        if ( open my $patch_file, '<', $crypto_patch_path ) {
            local $/ = undef;
            my $patch = <$patch_file>;
            close $patch_file;
            for my $required (
                'f99bbcd5afff69840f2bfed92458cd5ac092cf91',
                'Index: include/internal/threads_common.h',
                '+#if !defined(__SANITIZE_THREAD__)',
                ' #define __SANITIZE_THREAD__',
                ' #include <sanitizer/tsan_interface.h>'
              )
            {
                push @violations,
                  "crypto-tsan.yml: incomplete upstream macro patch $required"
                  if index( $patch, $required ) < 0;
            }
        }
        else {
            push @violations, 'crypto-tsan.yml: missing upstream macro patch';
        }
    }
    return @violations;
}

# The sole job allowed before review has no runner steps in the caller.
# Pin the called workflow as well, including outputs and caller identity.
# Only GitHub can enforce the external environment's reviewer rules.
sub supervisor_errors {
    my ( $texts, $blocks ) = @_;
    my $guard = <<'GUARD';
# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# Configure required reviewers and prevent self-review in GitHub before
# dispatch. The environment name alone provides no proof of protection.
---
name: Validation supervisor

on:
  workflow_call:
    inputs:
      entry:
        required: true
        type: string
      candidate:
        required: false
        type: string
        default: ''
    outputs:
      attempt:
        description: Run attempt that received the review
        value: ${{ jobs.review.outputs.attempt }}

permissions: {}

concurrency:
  group: review-${{ github.run_id }}-${{ github.run_attempt }}
  cancel-in-progress: false

jobs:
  review:
    name: Review ${{ inputs.entry }} for ${{ inputs.candidate || github.sha }} (attempt ${{ github.run_attempt }})
    environment: validation-supervisor
    runs-on: ubuntu-latest
    timeout-minutes: 5
    outputs:
      attempt: ${{ steps.approved.outputs.attempt }}
    steps:
      - name: Require the reviewed caller and source before checkout
        id: approved
        shell: bash
        env:
          REQUESTED_ENTRY: ${{ inputs.entry }}
          CANDIDATE_SHA: ${{ inputs.candidate || github.sha }}
          REVIEWED_ENTRY: ${{ vars.VALIDATION_WORKFLOW }}
          REVIEWED_SHA: ${{ vars.VALIDATION_SHA }}
          REVIEWED_WORKFLOW_SHA: ${{ vars.VALIDATION_WORKFLOW_SHA || vars.VALIDATION_SHA }}
        run: |
          set -euo pipefail
          [[ "$GITHUB_EVENT_NAME" == workflow_dispatch ]]
          [[ "$GITHUB_WORKFLOW_REF" == "$GITHUB_REPOSITORY/.github/workflows/$REQUESTED_ENTRY@$GITHUB_REF" ]]
          [[ "$REQUESTED_ENTRY" == "$REVIEWED_ENTRY" ]]
          [[ "$GITHUB_WORKFLOW_SHA" == "$GITHUB_SHA" && "$GITHUB_SHA" == "$REVIEWED_WORKFLOW_SHA" ]]
          [[ "$CANDIDATE_SHA" =~ ^[0-9a-f]{40}$ && "$CANDIDATE_SHA" == "$REVIEWED_SHA" ]]
          [[ "$REQUESTED_ENTRY" == build-windows.yml || "$CANDIDATE_SHA" == "$GITHUB_SHA" ]]
          [[ "$GITHUB_RUN_ATTEMPT" =~ ^[1-9][0-9]*$ ]]
          printf 'attempt=%s\n' "$GITHUB_RUN_ATTEMPT" >> "$GITHUB_OUTPUT"
GUARD
    my @errors;
    my $gate = 'reusable-supervisor.yml';
    push @errors, "$gate: supervisor guard changed or missing"
      if ( $texts->{$gate} // q{} ) ne $guard;
    for my $file ( sort keys %{$texts} ) {
        next if reusable_file($file);
        my $jobs = $blocks->{$file};
        my $call = <<'CALL';
    permissions: {}
    uses: ./.github/workflows/reusable-supervisor.yml
    with:
CALL
        $call .= "      entry: $file\n";
        $call .= '      candidate: ${{ inputs.source_ref }}' . "\n"
          if $file eq 'build-windows.yml';
        my $actual = $jobs->{supervisor} // q{};
        $actual =~ s/\n+\z/\n/x;
        push @errors, "$file: supervisor call changed or missing"
          if $actual ne $call;
        push @errors, supervisor_mapping_errors( $file, $texts->{$file}, $jobs );
        for my $job ( sort keys %{$jobs} ) {
            next if $job eq 'supervisor';
            push @errors,
              supervisor_dependency_errors( $file, $job, $jobs->{$job} );
        }
    }
    return @errors;
}

# Reject aliases, inline job maps and duplicate jobs that a physical
# line reader cannot resolve. Entry workflows keep jobs last.
sub supervisor_mapping_errors {
    my ( $file, $text, $jobs ) = @_;
    my @errors;
    my ( $header, $body ) = split /^jobs:\n/mx, $text, 2;
    push @errors, "$file: supervisor requires a plain jobs block"
      if !defined $body || $header =~ /^(?:jobs|["']jobs["'])\s*:/mx;
    my %seen;
    for my $line ( split /\n/x, $body // q{} ) {
        next if $line =~ /^\s*(?:[#]|$)/x || $line =~ /^[ ]{4}/x;
        my ($name) = $line =~ /^[ ]{2}([A-Za-z0-9_-]+):$/x;
        if ( !defined $name || !exists $jobs->{$name} || $seen{$name}++ ) {
            push @errors, "$file: supervisor requires plain job keys";
        }
    }
    return @errors;
}

# An explicit status function can bypass implicit success(). Require the
# previous output to name this attempt even on a partial rerun. The signer
# also needs to recognize an intentionally skipped APK producer.
sub supervisor_dependency_errors {
    my ( $file, $job, $body ) = @_;
    my $id = "$file/$job";
    my %prerequisites = (
        'build-android.yml/android-sign' => 'android',
        'build-windows.yml/build'        => 'windows-manual',
        'debian-derivatives.yml/piuparts' => 'debian-derivatives',
    );
    my $required = exists $prerequisites{$id}
      ? "[supervisor, $prerequisites{$id}]" : 'supervisor';
    my $condition = q{needs.supervisor.result == 'success'}
      . q{ && needs.supervisor.outputs.attempt == github.run_attempt};
    my $extra = supervisor_opt_in($id);
    $condition .= " && ($extra)" if length $extra;
    my $expected = '    if: ${{ ' . $condition . ' }}';
    my @lines = split /\n/x, $body;
    my @errors;
    push @errors, "$file: supervisor requires plain keys in $job"
      if grep { /^[ ]{4}[^ #]/x && !/^[ ]{4}[a-z-]+:/x } @lines;
    my @needs = grep { /^[ ]{4}needs:/x } @lines;
    my @conditions = grep { /^[ ]{4}if:/x } @lines;
    # A YAML plain scalar can continue on the next indented line.
    # Keep both guards first and require a new key immediately after.
    if (   @needs != 1
        || @conditions != 1
        || @lines < 3
        || $lines[0] ne "    needs: $required"
        || $lines[1] ne $expected
        || $lines[2] !~ /^[ ]{4}[a-z-]+:/x )
    {
        push @errors,
          "$file: supervisor dependency missing or bypassed in $job";
    }
    return @errors;
}

sub supervisor_opt_in {
    my ($id) = @_;
    my %conditions = (
        'build-linux.yml/system-openssl-floor' => 'inputs.linux_floor_toolchains',
        'build-linux.yml/mixed-interop' => 'inputs.java_mixed_interop',
        'build-linux.yml/tunnel-proxy-interop' => 'inputs.java_mixed_interop',
        'build-linux.yml/snark-interop' => 'inputs.snark_interop',
        'arch-artix.yml/arch-clean-chroot' => 'inputs.run_clean_chroot',
        'debian-derivatives.yml/debian-upgrade-lifecycle' => 'inputs.run_upgrade_lifecycle',
        'debian-derivatives.yml/ubuntu-upgrade-lifecycle' => 'inputs.run_ubuntu_upgrade_lifecycle',
        'debian-derivatives.yml/piuparts' => 'inputs.run_piuparts',
        'rpm-distribution.yml/fedora-vm-validation' => 'inputs.run_vm',
        'rpm-distribution.yml/fedora-atomic-vm' => 'inputs.run_atomic_vm',
        'validation.yml/perl-quality' => 'inputs.perl_style == true',
        'build-android.yml/android-ui' => 'inputs.android_ui == true',
        'build-android.yml/android' =>
          q{!(inputs.sign_release && inputs.unsigned_artifact_id != '')},
        'build-android.yml/android-sign' =>
          q{!cancelled() && inputs.sign_release && github.ref == 'refs/heads/main'}
          . q{ && ((inputs.unsigned_artifact_id == '' && needs.android.result == 'success')}
          . q{ || (inputs.unsigned_artifact_id != '' && needs.android.result == 'skipped'))},
    );
    return $conditions{$id} // q{};
}

sub static_interop_wiring_errors {
    my ($blocks_for) = @_;
    my @violations;
    my $snark_check =
      q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-snark-interop.cmake};
    my $skills = $blocks_for->{'validation.yml'}{'skills-static'} // q{};
    push @violations,
      'validation.yml: skills-static must run tests/check-snark-interop.cmake'
      if index( $skills, $snark_check ) < 0;

    my $interop = $blocks_for->{'build-linux.yml'}{'interop'} // q{};
    my $joined = $interop;
    $joined =~ s/\\\r?\n[ \t]*/ /gx;
    my $verdict_script =
      qr{tests/interop/check-ctest-verdicts[.]pl}x;
    my $verdict_xml = qr{interop-ctest[.]xml}x;
    my $verdict_pattern = qr{
        perl [ ] $verdict_script [ ] $verdict_xml [ ] ([^\n]*)
    }x;
    my $selection =
      q{-R '^(interop-(reference|reference-vectors|vectors|hybrid|identity|su3-P(256|384|521)|static)|snark-interop-static)$'};
    for my $required (
        '-DI2PD_REQUIRE_PERL=ON',
        $selection,
        'perl tests/interop/check-ctest-verdicts.pl interop-ctest.xml'
      )
    {
        push @violations,
          "build-linux.yml: interop job missing static interop wiring: $required"
          if index( $joined, $required ) < 0;
    }
    my ($verdicts) = $joined =~ $verdict_pattern;
    for my $name ( 'interop-static', 'snark-interop-static' ) {
        push @violations,
          "build-linux.yml: interop verdict list missing $name"
          if !defined $verdicts
          || $verdicts !~ /(?:^|\s)\Q$name\E(?:\s|\z)/x;
    }
    return @violations;
}

sub floor_adapter_errors {
    my ($job) = @_;
    my $link = indented_named_step( $job,
        'Link the cgo lifecycle adapter against the built core' ) // '';
    my $upload = indented_named_step( $job,
        'Upload distribution toolchain evidence' ) // '';
    $link =~ s/\\\n[ \t]*/ /gx;
    my ($command) = $link =~ /^[ \t]*(go[ ]build[ ].*)$/mx;
    my @errors;
    for my $flag (
        qw(-buildmode=pie -buildvcs=false -mod=readonly -linkmode=external ./tests/cgo),
        '-extldflags=-Wl,-z,text,--require-defined=C_RunPeerTest' )
    {
        push @errors, "build-linux.yml: cgo link missing $flag"
          unless defined $command
          && $command =~ /[\s",]\Q$flag\E(?:[\s"]|\z)/x;
    }
    my ($test) = $link =~ /^[ \t]*(go[ ]test[ ].*)$/mx;
    for my $flag (
        qw(-buildmode=pie -buildvcs=false -mod=readonly -count=1 -json -linkmode=external ./libi2pd_wrapper),
        '-extldflags=-Wl,-z,text' )
    {
        push @errors, "build-linux.yml: cgo test missing $flag"
          unless defined $test && $test =~ /[\s"]\Q$flag\E(?:[\s"]|\z)/x;
    }
    for my $evidence (qw(floor-adapter-link.log floor-adapter-test.jsonl)) {
        push @errors, "build-linux.yml: missing cgo evidence $evidence"
          unless $link =~ /[|][ ]tee[ ]\Q$evidence\E[ \t]*$/mx
          && $upload =~ /^[ \t]*\Q$evidence\E[ \t]*$/mx;
    }
    my $cases = join q{ },
      qw(TestHostArgumentBoundary TestEmbeddedConfigurationAndDrain TestDirectoryLeaseRefusal);
    if (   index( $link, "for name in $cases; do" ) < 0
        || index( $link, 'jq -se --arg name "$name"' ) < 0
        || index( $link,
            'select(.Action == "pass" and .Test == $name)] | length == 1' ) < 0 )
    {
        push @errors, 'build-linux.yml: cgo test case evidence missing';
    }
    my $sha_printf = qr/printf[ ]'%s\\n'[ ]"\$GITHUB_SHA"/x;
    my $sha_output = qr/[ ]>[ ]floor-source\.sha/x;
    push @errors, 'build-linux.yml: missing cgo source SHA evidence'
      unless $job =~ /^[ \t]*$sha_printf ${sha_output}[ \t]*$/mx
      && $upload =~ /^[ \t]*floor-source\.sha[ \t]*$/mx;
    return @errors;
}

sub split_job_errors {
    my ( $dir, $files, $blocks_for ) = @_;
    my @violations;

    # The manual lanes are split by concern: Linux builds and packaging
    # checks, Android, and the validation lanes (Doxygen, compile-free agent
    # checks, Perl quality, sanitizers and fuzzing). A job must live in its
    # owning workflow, and the former aggregate names must not return.
    my %split_jobs = (
        'build-linux.yml' =>
          [qw(install-components interop no-torrents system-openssl-floor)],
        'build-android.yml' => [qw(android android-ui android-sign)],
        'validation.yml'    =>
          [qw(source-docs skills-static perl-quality sanitizers fuzz-smoke)],
    );
    my %job_owner;
    for my $file ( sort keys %split_jobs ) {
        if ( !exists $blocks_for->{$file} ) {
            push @violations, "$file: missing split workflow";
            next;
        }
        for my $job ( @{ $split_jobs{$file} } ) {
            if ( !exists $blocks_for->{$file}{$job} ) {
                push @violations, "$file: missing job '$job'";
            }
            $job_owner{$job} = $file;
        }
    }

    if ( my $floor = $blocks_for->{'build-linux.yml'}{'system-openssl-floor'} ) {
        push @violations, floor_adapter_errors($floor);
    }
    if ( my $no_torrents = $blocks_for->{'build-linux.yml'}{'no-torrents'} ) {
        for my $required ( '-DWITH_TORRENTS=OFF',
            'ctest --test-dir build-no-torrents' )
        {
            push @violations,
              "build-linux.yml: no-torrents must include $required"
              if index( $no_torrents, $required ) < 0;
        }
    }

    # Native compile failures must not hide the timer API policy itself.
    my $timer_guard_job = $blocks_for->{'validation.yml'}{'skills-static'}
      // '';
    my @timer_guard_lines = split /\n/x, $timer_guard_job;
    for my $command (
        q{cmake -DPROJECT_ROOT="$PWD" -P tests/check-timer-cancellation.cmake},
q{cmake -DPROJECT_ROOT="$PWD" -DBINARY_DIR="$RUNNER_TEMP/timer-contract" -P tests/test-timer-cancellation-contract.cmake}
      )
    {
        push @violations,
          'validation.yml: missing independent timer API contract'
          unless
          grep { my $line = $_; $line =~ s/\A\s+|\s+\z//gx; $line eq $command }
          @timer_guard_lines;
    }
    push @violations,
      'validation.yml: timer API contract must not wait on builds'
      if $timer_guard_job =~ /^[ ]{4}needs:(?![ ]supervisor$)/mx;

    for my $legacy (qw(build.yml fuzz.yml)) {
        if ( -f File::Spec->catfile( $dir, $legacy ) ) {
            push @violations,
              "$legacy: the aggregate workflow was split by concern";
        }
    }
    for my $job ( sort keys %job_owner ) {
        for my $file ( @{$files} ) {
            next if $file eq $job_owner{$job};
            if ( exists $blocks_for->{$file}{$job} ) {
                push @violations,
                  "$file: job '$job' belongs to $job_owner{$job}";
            }
        }
    }
    return @violations;
}

sub sanitizer_evidence_errors {
    my ($sanitizers) = @_;
    my @violations;
    my $active = $sanitizers;
    $active =~ s/^[ \t]*[#].*$//mgx;
    $active =~ s/\\\n\s*/ /gx;
    for my $phase (
        [ 'configure', qr/cmake\s+-S\s+build\s+-B\s+build-sanitizers/x ],
        [ 'build',     qr/cmake\s+--build\s+build-sanitizers/x ]
      )
    {
        my ( $name, $command ) = @{$phase};
        my $tee_stderr = qr/ [^\n]* 2>&1 \s* \| \s* tee \s+ /x;
        push @violations,
"validation.yml: sanitizer build evidence missing: $name stderr capture"
          unless $active =~
          /$command $tee_stderr sanitizer-\Q$name\E[.]log(?:\s|$)/x;
    }
    my $build_block =
      indented_named_step( $active, 'Build and run sanitizer CTest matrix' );
    push @violations,
"validation.yml: sanitizer build evidence missing: pipeline failure propagation"
      unless defined $build_block && $build_block =~ /set[ ]-euo[ ]pipefail/x;
    my $upload_block =
      indented_named_step( $active, 'Upload sanitizer test logs' );
    for my $required (
        'if: always()',
        'uses: actions/upload-artifact',
        'sanitizer-configure.log',
        'sanitizer-build.log',
        'build-sanitizers/CMakeCache.txt',
        'build-sanitizers/CMakeFiles/CMakeConfigureLog.yaml'
      )
    {
        push @violations,
          "validation.yml: sanitizer build evidence missing: upload $required"
          if !defined $upload_block
          || index( $upload_block, $required ) < 0;
    }
    push @violations, sanitizer_image_errors( $active, $upload_block );
    return @violations;
}

# A path listed for upload does not prove its image was hashed.
sub sanitizer_image_errors {
    my ( $active, $upload ) = @_;
    my @violations;
    my $identity_step =
      indented_named_step( $active, 'Record sanitizer reproduction identities' )
      // q{};

    # Shell backslash-newline continuations join the real loop list.
    ( my $loop_step = $identity_step ) =~ s/\\\r?\n[ \t]*/ /gx;
    my ($list) = $loop_step =~ / for [ ] image [ ] in [ ] ([^;\n]+) ; [ ] do /x;
    my %hashed = map { $_ => 1 } split /\s+/x, $list // q{};
    for my $image (
        qw(test-eddsa test-i2ptunnel-stop test-i2ptunnel-targets
        test-eciesx25519-ratchet-session test-runnableservice-lifecycle
        test-i2cp-session-lifecycle test-ntcp2-session-confirmed-payload
        test-i2np-dispatch-policy test-tui-ipc-regression
        test-torrents-scheduler test-privsep-protocol)
      )
    {
        my $path = "build-sanitizers/tests/$image";
        if (   !$hashed{$image}
            || !defined $upload
            || $upload !~ /^[ ]+\Q$path\E[ ]*$/mx )
        {
            push @violations,
              "validation.yml: sanitizer executable evidence missing: $image";
        }
    }

    # Publishing the binaries alone loses the revision and hashes.
    if ( !defined $upload || $upload !~ /^[ ]+sanitizer-evidence[ ]*$/mx ) {
        push @violations,
'validation.yml: sanitizer identity evidence missing: upload directory';
    }
    for my $marker (
        'if: always()',
        'set -euo pipefail',
        'sha256sum "$image_path" >> sanitizer-evidence/images.sha256',
        'image_path="build-sanitizers/tests/$image"',
        'sanitizer-evidence/revision.txt',
        'sanitizer-evidence/missing-images.txt'
      )
    {
        if ( index( $identity_step, $marker ) < 0 ) {
            push @violations,
              "validation.yml: sanitizer identity evidence missing: $marker";
        }
    }
    return @violations;
}

sub opt_in_errors {
    my ($blocks_for) = @_;
    my @violations;

    # The expensive opt-in lanes stay opt-in: an Android API 29 emulator boot or
    # a Perl::Critic run on every dispatch is a cost regression, and an
    # accidental `if:` removal is otherwise invisible until the job starts.
    my %input_gate = (
        'build-linux.yml' => {
            'system-openssl-floor' => 'linux_floor_toolchains',
            'mixed-interop'        => 'java_mixed_interop',
            'tunnel-proxy-interop' => 'java_mixed_interop',
            'snark-interop'        => 'snark_interop'
        },
        'build-android.yml' =>
          { 'android-ui' => 'android_ui', 'android-sign' => 'sign_release' },
        'validation.yml' => { 'perl-quality' => 'perl_style' },
    );
    for my $file ( sort keys %input_gate ) {
        next unless exists $blocks_for->{$file};
        for my $job ( sort keys %{ $input_gate{$file} } ) {
            my $input = $input_gate{$file}{$job};
            if ( !exists $blocks_for->{$file}{$job} ) {
                push @violations, "$file: missing opt-in job '$job'";
                next;
            }
            if ( $blocks_for->{$file}{$job} !~ /\binputs\.\Q$input\E\b/x ) {
                push @violations,
                  "$file: job '$job' must stay gated on inputs.$input";
            }
        }
    }
    return @violations;
}

# Step bodies end at the next item at the Android job's step indentation.
sub android_step_body {
    my ( $job, $step_name ) = @_;
    my $step_item = qr/ ^ [ ]{6} - [ ] /mx;
    my ($body) = $job =~ / $step_item name: [ ] \Q$step_name\E \n
        (.*?) (?= $step_item | \z ) /sx;
    return $body;
}

sub android_ui_errors {
    my ($ui) = @_;
    my @violations;
    my $acceleration =
      android_step_body( $ui, 'Verify KVM access for the Android UI runner' );
    push @violations,
'build-android.yml: Android UI must verify runner-only KVM access before building'
      if !defined($acceleration)
      || index( $ui, 'Verify KVM access' ) >
      index( $ui, 'Build Android x86_64' )
      || index( $acceleration, q{sudo chown -- "$UID" /dev/kvm} ) < 0
      || index( $acceleration, q{sudo chmod u+rw /dev/kvm} ) < 0
      || index(
        $acceleration,
q{timeout --kill-after=5s 15s "$ANDROID_HOME/emulator/emulator" -accel-check}
      ) < 0
      || index( $acceleration,
        q{grep -Fxq '0' "$RUNNER_TEMP/emulator-acceleration.txt"} ) < 0;
    my $boot = android_step_body( $ui, 'Boot API 29 emulator' );
    push @violations,
      'build-android.yml: Android emulator startup must check process liveness'
      if !defined($boot)
      || index( $boot, q{emulator_pid=$!} ) < 0
      || index( $boot, q{kill -0 "$emulator_pid"} ) < 0
      || index( $boot, q{-s emulator-5554 get-state} ) < 0
      || index( $boot, q{-s emulator-5554 shell getprop sys.boot_completed} ) <
      0;
    push @violations,
'build-android.yml: Android AVD producer and emulator must share a verified lookup directory'
      if !defined($boot)
      || index( $boot, q{export ANDROID_AVD_HOME="$RUNNER_TEMP/openi2pd-avd"} )
      < 0
      || index( $boot, q{--path "$ANDROID_AVD_HOME/openi2pd-api29.avd"} ) < 0
      || index( $boot, q{"$emulator" -list-avds} ) < 0
      || index( $boot, q{grep -Fxq 'openi2pd-api29'} ) < 0;
    push @violations, android_instrumentation_errors($ui);
    return @violations;
}

sub android_instrumentation_errors {
    my ($ui) = @_;
    my @violations;
    my $diagnostics =
      android_step_body( $ui, 'Collect emulator diagnostics on failure' );
    push @violations,
      'build-android.yml: Android emulator diagnostics must be bounded'
      if !defined($diagnostics)
      || $diagnostics !~ /^[ ]{8}timeout-minutes:[ ]1$/mx
      || index( $diagnostics,
        q{timeout --kill-after=5s 15s "$ADB" -s emulator-5554 logcat} ) < 0;
    my $instrumentation = android_step_body( $ui,
        'Run UI and accessibility instrumentation tests' );
    push @violations,
'build-android.yml: Android instrumentation needs a deadline before diagnostics'
      if !defined($instrumentation)
      || $instrumentation !~ /^[ ]{8}timeout-minutes:[ ]32$/mx
      || index(
        $instrumentation,
q{timeout --kill-after=15s 30m ./gradlew :i2pd:connectedDebugAndroidTest}
      ) < 0;

    for my $report (
        'emulator.log',              'logcat.txt',
        'emulator-acceleration.txt', 'instrumentation-state.txt'
      )
    {
        push @violations,
"build-android.yml: missing Android emulator diagnostic artifact $report"
          if index( $ui, q{${{ runner.temp }}/} . $report ) < 0;
    }
    return @violations;
}

sub android_provenance_errors {
    my ($sign)     = @_;
    my $input      = 'Require one build artifact ID';
    my $verify     = 'Verify unsigned APK provenance before download';
    my $input_body = android_step_body( $sign, $input )  // '';
    my $proof      = android_step_body( $sign, $verify ) // '';
    my $first      = index( $sign, "- name: $input" );
    my $verify_at  = index( $sign, "- name: $verify" );
    my $download   = index( $sign, 'uses: actions/download-artifact@' );
    my @violations;
    push @violations, 'build-android.yml: check APK provenance before download'
      if $first < 0 || $verify_at <= $first || $download <= $verify_at;
    push @violations, 'build-android.yml: missing APK provenance commit check'
      if
      index( $input_body, q{[[ "$INPUT_EXPECTED_COMMIT" == "$GITHUB_SHA" ]]} )
      < 0;

    for my $marker (
q{APK_ARTIFACT_ID: ${{ inputs.unsigned_artifact_id || needs.android.outputs.unsigned-apk-id }}},
        q{PRODUCER_RUN_ID: ${{ inputs.unsigned_run_id || github.run_id }}},
        q{set -euo pipefail},
        q{gh api "repos/$GITHUB_REPOSITORY/actions/runs/$PRODUCER_RUN_ID"},
        q{jq -e --arg run "$PRODUCER_RUN_ID" --arg sha "$GITHUB_SHA"},
        q{(.id | tostring) == $run},
        q{.repository.full_name == $repo},
        q{.head_repository.full_name == $repo},
        q{.path == ".github/workflows/build-android.yml"},
        q{.event == "workflow_dispatch" and .head_branch == "main"},
        q{.head_sha == $sha},
        q{gh api "repos/$GITHUB_REPOSITORY/actions/artifacts/$APK_ARTIFACT_ID"},
        q{jq -e --arg artifact "$APK_ARTIFACT_ID" --arg run "$PRODUCER_RUN_ID"},
        q{--arg sha "$GITHUB_SHA" --arg repo_id "$GITHUB_REPOSITORY_ID"},
        q{(.id | tostring) == $artifact},
        q{.name == "android-production-unsigned" and .expired == false},
        q{(.workflow_run.id | tostring) == $run},
        q{(.workflow_run.repository_id | tostring) == $repo_id},
        q{(.workflow_run.head_repository_id | tostring) == $repo_id},
        q{.workflow_run.head_branch == "main"},
        q{.workflow_run.head_sha == $sha}
      )
    {
        push @violations,
          "build-android.yml: missing APK provenance check $marker"
          if $proof !~ /^[ ]+\Q$marker\E/mx;
    }
    return @violations;
}

sub android_signing_errors {
    my ($android) = @_;
    my @violations;

    # Only the isolated, explicitly approved job can access signing secrets.
    my $sign = $android->{'android-sign'} // '';
    push @violations, android_provenance_errors($sign);
    for my $marker (
        q{environment: android-openi2pd-release},
        q{github.ref == 'refs/heads/main'},
        q{needs: [supervisor, android]},
        q{inputs.unsigned_artifact_id},
        q{inputs.unsigned_run_id},
        q{inputs.expected_commit},
q{artifact-ids: ${{ inputs.unsigned_artifact_id || needs.android.outputs.unsigned-apk-id }}},
        q{run-id: ${{ inputs.unsigned_run_id || github.run_id }}},
        q{github-token: ${{ github.token }}},
        q{V3.0 Signer: certificate SHA-256 digest: $EXPECTED_CERT},
        q{grep -Eiq 'certificate DN:.*CN=Android Debug'},
        q{grep -Fxq 'version=4.3.1' signing-input/BUILDINFO},
        q{grep -Fxq 'platform=android-arm64-unsigned' signing-input/BUILDINFO},
        q{grep -Fxq "commit=$EXPECTED_COMMIT" signing-input/BUILDINFO},
        q{grep -Fxq "run=$UNSIGNED_RUN_ID" signing-input/BUILDINFO}
      )
    {
        push @violations, "build-android.yml: signing boundary lacks $marker"
          if index( $sign, $marker ) < 0;
    }
    my ($permissions) = $sign =~ /^([ ]{4}permissions:\n(?:[ ]{6}[^\n]*\n)*)/mx;
    push @violations,
      'build-android.yml: signer must have only actions: read permission'
      if !defined($permissions)
      || $permissions ne
"    permissions:\n      actions: read  # Read the verified unsigned APK artifact.\n";
    push @violations, 'build-android.yml: signer must not run repository code'
      if $sign =~ /actions\/checkout|gradlew|uses:\s*\.\//x;
    my $package_check =
q{grep -Eq "^package: name='dev[.]uhden[.]i2pd' versionCode='[0-9]+'" <<<"$badging"};
    my $version_check =
q{grep -Eq "^package: name='dev[.]uhden[.]i2pd' versionCode='4030103' versionName='4[.]3[.]1'( |$)" <<<"$badging"};
    my $api_floor = q{grep -Fxq "minSdkVersion:'29'" <<<"$badging"};
    for my $step ( 'Inspect and align production APK',
        'Verify production certificate and APK integrity' )
    {
        my $body = android_step_body( $sign, $step );
        push @violations,
          "build-android.yml: exact APK package check missing in $step"
          if !defined($body) || index( $body, $package_check ) < 0;
        push @violations,
          "build-android.yml: exact APK version check missing in $step"
          if !defined($body) || index( $body, $version_check ) < 0;
        push @violations,
          "build-android.yml: exact APK API floor check missing in $step"
          if !defined($body) || index( $body, $api_floor ) < 0;
        my $abi_check =
q{test "$(awk -F/ '$1 == "lib" { print $2 }' <<<"$listing" | sort -u)" = arm64-v8a};
        push @violations,
          "build-android.yml: exact APK ABI check missing in $step"
          if !defined($body) || index( $body, $abi_check ) < 0;
    }
    my $secrets_namespace   = 'secrets.OPENI2PD_';
    my $release_environment = 'android-openi2pd-release';
    for my $job ( keys %{$android} ) {
        next if $job eq 'android-sign';
        push @violations, "build-android.yml: signing credentials in $job"
          if $android->{$job} =~
/\Q$release_environment\E | \Q$secrets_namespace\E (?:KEYSTORE_|KEY_PASSWORD)/x;
    }
    return @violations;
}

sub stage_candidate_errors {
    my ( $root, $windows, $jobs ) = @_;
    my @violations;
    my $action_path =
      File::Spec->catfile( $root, '.github', 'actions', 'stage-candidate',
        'action.yml' );
    open my $fh, '<', $action_path
      or return "stage-candidate: cannot read $action_path: $!";
    my $action = do { local $/ = undef; <$fh> };
    close $fh;
    my $revision = <<'REVISION';
        test "$GITHUB_REF" = refs/heads/main
        test "$GITHUB_WORKFLOW_SHA" = "$GITHUB_SHA"
        if [[ -n "$SOURCE_REF" ]]; then
          test "$RUNNER_OS" = Windows
          [[ "$SOURCE_REF" =~ ^[0-9a-f]{40}$ ]]
          source_commit=$(git rev-parse --verify "${SOURCE_REF}^{commit}")
          [[ "$source_commit" == "$SOURCE_REF" ]]
        else
          source_commit="$GITHUB_SHA"
        fi
        test "$(git rev-parse HEAD)" = "$source_commit"
REVISION
    push @violations, 'stage-candidate: changed source revision guard'
      if index( $action, "        set -euo pipefail\n$revision" ) < 0;
    for my $marker (
        q{source_ref:},
        q{SOURCE_REF: ${{ inputs.source_ref }}},
        q{name="openi2pd-$version-$PLATFORM-$source_commit"},
        q{"commit=$source_commit"},
        q{elif [[ "$RUNNER_OS" == Windows ]]; then},
        q{archive="$name.zip"},
        q{STAGE_ARCHIVE="$archive"},
        q{-tzip -mx=9 -mmt=off -bso0 -bsp0 $zip .},
q{sha256sum BUILDINFO LICENSE LICENSE.i2pd-tools NOTICE "$archive" > SHA256SUMS}
      )
    {
        push @violations, "stage-candidate: pinned ZIP contract lacks $marker"
          if index( $action, $marker ) < 0;
    }
    $windows //= q{};
    push @violations, windows_source_errors($jobs);
    push @violations, windows_manual_errors($jobs);
    $windows =~ s/^[ \t]*[#].*$//mgx;
    my $ref = q{ref: ${{ inputs.source_ref || github.sha }}};
    my @refs = $windows =~ /^[ ]{10}\Q$ref\E$/mgx;
    push @violations,
      'build-windows.yml: pinned rebuild checkout ref count must be three'
      if @refs != 3;
    for my $marker (
        q{source_ref:},
        q{description: Reviewed full 40-character commit SHA for a release rebuild},
        q{if [[ ! "$SOURCE_REF" =~ ^[0-9a-f]{40}$ ]]; then},
        q{$env:SOURCE_REF -cnotmatch '\A[0-9a-f]{40}\z'},
        q{$revision = git -C $env:GITHUB_WORKSPACE rev-parse --verify HEAD},
        q{("revision=" + $revision), ("workflow_sha=" + $env:GITHUB_SHA)},
        "path: .workflow-stage\n",
        q{sparse-checkout: .github/actions/stage-candidate},
        q{test "$(git -C .workflow-stage rev-parse --verify HEAD)" = "$GITHUB_SHA"},
        q{cp .workflow-stage/.github/actions/stage-candidate/action.yml},
        q{cp .workflow-stage/.github/actions/stage-candidate/version.cmake},
        q{source_ref: ${{ inputs.source_ref }}}
      )
    {
        push @violations,
          "build-windows.yml: pinned rebuild contract lacks $marker"
          if index( $windows, $marker ) < 0;
    }
    push @violations,
      'build-windows.yml: Windows candidate packaging must use ZIP, not tar.gz'
      if index( $windows, '.tar.gz' ) >= 0;
    return @violations;
}

# The script that bundles an older release can come from a newer workflow.
# Build and test the original checkout before installing that script.
sub windows_source_errors {
    my ($jobs) = @_;
    my @errors;
    my $source = <<'SOURCE';
        with:
          ref: ${{ inputs.source_ref || github.sha }}
          persist-credentials: false
      - name: Require the reviewed source commit
        id: candidate
        shell: bash
        env:
          EXPECTED_SHA: ${{ inputs.source_ref || github.sha }}
        run: |
          set -euo pipefail
          test "$(git rev-parse --verify HEAD)" = "$EXPECTED_SHA"
SOURCE
    my $checkout = qr/^[ ]{6}-[ ]uses:[ ]actions\/checkout\@[0-9a-f]{40}/mx;
    my $ref = q{ref: ${{ inputs.source_ref || github.sha }}};
    for my $job (qw(windows-manual build build-msvc)) {
        my $body = $jobs->{$job} // q{};
        my @pins = $body =~ /^[ ]{10}\Q$ref\E$/mgx;
        push @errors, "build-windows.yml: unverified source checkout in $job"
          unless @pins == 1 && $body =~ /$checkout [^\n]* \n \Q$source\E/x;
        next if $job eq 'windows-manual';
        my $condition =
          q{if: ${{ always() && steps.candidate.outcome == 'success' && inputs.heap_diagnostics }}};
        push @errors, "build-windows.yml: ungated diagnostics in $job"
          unless $body =~ /^[ ]{8}\Q$condition\E$/mx;
    }
    my $msvc = $jobs->{'build-msvc'} // q{};
    my $rebuild = <<'REBUILD';
      - name: Build MSVC TUI and tests
        env:
          EXPECTED_SHA: ${{ inputs.source_ref || github.sha }}
        run: |
          # An older release can predate some of the named test targets.
          # Build its default graph before applying the same CTest filter.
          if ($env:EXPECTED_SHA -cne $env:GITHUB_SHA) {
            "MSVC source $env:EXPECTED_SHA, workflow $env:GITHUB_SHA." >> $env:GITHUB_STEP_SUMMARY
            'Build the default targets of this source and apply the current CTest filter.' >> $env:GITHUB_STEP_SUMMARY
            'Only cases in ctest-msvc.xml count as evidence for this source revision.' >> $env:GITHUB_STEP_SUMMARY
            cmake --build build-msvc --config Release --parallel 2
            exit $LASTEXITCODE
          }
          cmake --build build-msvc --config Release --parallel 2 `
REBUILD
    push @errors, 'build-windows.yml: missing MSVC rebuild for older targets'
      if index( $msvc, $rebuild ) < 0;
    my $build = $jobs->{build} // q{};
    my $last_position = -1;
    for my $step (
        'Run CTest', 'Stage Windows install tree',
        'Require one compiled manual from this attempt',
        'Include compiled offline help',
        'Check the staged manual against the producer digest',
        'Load current staging action for pinned rebuild',
        'Apply current staging action for pinned rebuild',
        'Record windows-x86-64-clang-install candidate provenance'
      )
    {
        my $position = index( $build, "      - name: $step\n" );
        push @errors, "build-windows.yml: missing or misplaced step $step"
          if $position <= $last_position;
        $last_position = $position;
    }
    return @errors;
}

sub windows_manual_errors {
    my ($jobs) = @_;
    my @errors;
    my $manual = $jobs->{'windows-manual'} // q{};
    for my $line (
        q{artifact: ${{ steps.upload.outputs.artifact-id }}},
        q{digest: ${{ steps.manual.outputs.sha256 }}},
        q{attempt: ${{ github.run_attempt }}},
        q{"sha256=$($hash.ToLowerInvariant())" >> $env:GITHUB_OUTPUT}
      )
    {
        push @errors, 'build-windows.yml: missing manual producer output'
          unless $manual =~ /^[ ]+\Q$line\E$/mx;
    }
    my $build = $jobs->{build} // q{};
    for my $line (
        q{MANUAL_ATTEMPT: ${{ needs.windows-manual.outputs.attempt }}},
        q{MANUAL_ID: ${{ needs.windows-manual.outputs.artifact }}},
        q{[[ "$MANUAL_ATTEMPT" == "$GITHUB_RUN_ATTEMPT" ]]},
        q{[[ "$MANUAL_ID" =~ ^[1-9][0-9]*$ ]]},
        q{artifact-ids: ${{ needs.windows-manual.outputs.artifact }}},
        q{merge-multiple: true},
        q{digest-mismatch: error},
        q{path: windows-stage/share/doc/i2pd},
        q{MANUAL_SHA256: ${{ needs.windows-manual.outputs.digest }}},
        q{[[ "$MANUAL_SHA256" =~ ^[0-9a-f]{64}$ ]]},
        q{printf '%s  openi2pd.chm\n' "$MANUAL_SHA256" | sha256sum -c -}
      )
    {
        push @errors, 'build-windows.yml: missing manual artifact guard'
          unless $build =~ /^[ ]+\Q$line\E$/mx;
    }
    return @errors;
}

sub android_split_errors {
    my ($jobs) = @_;
    my @violations;
    my $main = $jobs->{android}      // q{};
    my $ui   = $jobs->{'android-ui'} // q{};
    push @violations,
      'build-android.yml: Android dependency boundary in emulator'
      if index( $ui, '-Pi2pd.abis=x86_64 ' ) < 0
      || index( $ui, '-Pandroid.injected.build.abi=x86_64 ' ) < 0
      || index( $ui, q{-Pi2pd.cmakeArgs="$I2PD_ANDROID_CMAKE_ARGS"} ) < 0;
    push @violations,
      'build-android.yml: Android dependency boundary narrowed by injection'
      if index( $main, '-Pandroid.injected.build.abi=' ) >= 0;
    my $assemble = 'Build and verify both Android ABI splits';
    for my $name ( 'Android JVM unit tests',
        'Android Lint', 'Generate and check Android Javadoc', $assemble )
    {
        my $step = android_step_body( $main, $name ) // q{};
        $step =~ s/^[ \t]*\#[^\n]*$//mgx;
        my @selection = $step =~ /-Pi2pd[.]abis=([^\s\\]+)/gx;
        push @violations,
          "build-android.yml: Android dependency boundary in $name"
          if @selection != 1
          || $selection[0] ne 'arm64-v8a,x86_64'
          || index( $step, q{-Pi2pd.cmakeArgs="$I2PD_ANDROID_CMAKE_ARGS"} ) < 0;
    }
    my $apk = android_step_body( $main, $assemble ) // q{};
    for my $required (
        'for variant in debug release;',
        'for abi in arm64-v8a x86_64;',
        q{-name "i2pd-$abi-$suffix.apk"},
        q{test "$architectures" = "$abi"},
        q{grep -Fq "$machine" <<<"$file_output"},
        'verify_apk_zip_and_dex() {',
        q{unzip -tq "$apk" >/dev/null},
        q{verify_apk_zip_and_dex "$apk" "$variant $abi"},
        'accepted_lint_ids=()',
        q{grep -oE '<issue[^>]*>' "$report"},
        'Unexpected Android Lint warning ID(s)',
        q{find app/build -type f -name 'i2pd-universal-*.apk'},
        q{verify_apk_zip_and_dex "$apk" "universal"},
        q{find app/build -type f -name '*androidTest*.apk'},
        q{verify_apk_zip_and_dex "$apk" "instrumentation"},
      )
    {
        push @violations,
          "build-android.yml: Android dependency boundary lacks $required"
          if index( $apk, $required ) < 0;
    }
    my $api_floor_check = q{grep -Fxq "minSdkVersion:'29'" <<<"$badging"};
    my $assemble_floors = () = $apk =~ /\Q$api_floor_check\E/gx;
    push @violations,
'build-android.yml: APK verification must check API 29 floor on every produced APK'
      if $assemble_floors != 3;
    my $unsigned = android_step_body( $main,
        'Verify the unsigned APK product and ABI version' ) // q{};
    my $unsigned_floors = () = $unsigned =~ /\Q$api_floor_check\E/gx;
    push @violations,
'build-android.yml: unsigned APK verification must check API 29 floor on every produced APK'
      if $unsigned_floors != 3;
    return @violations;
}

sub android_native_errors {
    my ( $root, $blocks_for ) = @_;
    my @violations =
      android_split_errors( $blocks_for->{'build-android.yml'} // {} );

    # Check each CMake invocation in its own step. A correctly
    # configured sibling cannot satisfy a missing dependency or ABI.
    for my $selection (
        [ 'android', 'arm64', 'arm64-android', 'arm64-v8a', 'build-android' ],
        [
            'android', 'x86_64', 'x64-android', 'x86_64',
            'build-android-x86_64'
        ],
        [
            'android-ui',  'x86_64',
            'x64-android', 'x86_64',
            'build-android-x86_64'
        ],
      )
    {
        my ( $job, $label, $triplet, $abi, $directory ) = @{$selection};
        if ( !exists $blocks_for->{'build-android.yml'}{$job} ) {
            push @violations,
              "build-android.yml: missing Android dependency job '$job'";
            next;
        }
        my $active = $blocks_for->{'build-android.yml'}{$job};
        $active =~ s/^[ \t]*\#[^\n]*$//mgx;
        my $step = android_step_body( $active, "Build Android $label" ) // q{};
        for my $required (
            q{-DVCPKG_OVERLAY_TRIPLETS="$GITHUB_WORKSPACE/contrib/ci/android"},
            "-DVCPKG_TARGET_TRIPLET=$triplet ",
            "-DANDROID_ABI=$abi ",
            '-DANDROID_PLATFORM=android-29 ',
            "-B $directory -G Ninja",
            '-DI2PD_BUILD_IRC=ON ',
            "--build $directory --parallel 2 --target i2pd_jni i2pd_irc_jni",
            "file $directory/libopeni2pd_irc.so",
          )
        {
            push @violations,
"build-android.yml: Android dependency boundary in $job/$abi lacks $required"
              if index( $step, $required ) < 0;
        }
        while ( $step =~ /-DVCPKG_TARGET_TRIPLET=([^\s\\]+)/gx ) {
            push @violations,
"build-android.yml: Android dependency boundary has wrong triplet in $job"
              if $1 ne $triplet;
        }
        my $prefix =
          q{=${{ github.workspace }}/} . "$directory/vcpkg_installed/$triplet";
        my $mapped =
          $abi eq 'x86_64'
          ? 'I2PD_ANDROID_X64_PREFIX'
          : 'I2PD_ANDROID_ARM64_PREFIX';
        my @settings =
          $job eq 'android-ui' ? qw(CMAKE_PREFIX_PATH BOOST_ROOT) : $mapped;
        for my $setting (@settings) {
            push @violations,
"build-android.yml: Android dependency boundary in $job lacks $setting"
              if index( $active, "-D$setting$prefix" ) < 0;
        }
        my $path = File::Spec->catfile( $root, 'contrib', 'ci', 'android',
            "$triplet.cmake" );
        if ( open my $overlay, '<', $path ) {
            my $text = do { local $/ = undef; <$overlay> };
            close $overlay
              or push @violations,
"build-android.yml: Android dependency boundary cannot close $path";
            $text =~ s/^[ \t]*\#[^\n]*$//mgx;
            my $include = index( $text,
                    q{include("$ENV{VCPKG_ROOT}/triplets/}
                  . $triplet
                  . q{.cmake")} );
            my $floor = index( $text, 'set(VCPKG_CMAKE_SYSTEM_VERSION 29)' );
            my $build_type = index( $text, 'set(VCPKG_BUILD_TYPE release)' );
            push @violations,
"build-android.yml: Android dependency boundary has invalid overlay $triplet"
              if $include < 0
              || $floor <= $include
              || $build_type <= $include;
        }
        else {
            push @violations,
"build-android.yml: Android dependency boundary lacks overlay $triplet";
        }
    }
    return @violations;
}

sub android_java_probe_errors {
    my ($text) = @_;
    my @violations;

    # The Java 25 probe must consume the same R8 dependency as AGP.
    my $probe_heading = '- name: Probe Java 25 D8/R8 dexing';
    my ($probe) =
      $text =~ /[ ]{6}\Q$probe_heading\E\n(.*?)(?=[ ]{6}-[ ]name:|\z)/sx;
    for my $required (
'(cd android && ./gradlew --no-daemon --warning-mode all writeJava25R8Classpath)',
        'R8_JAR=$(cat android/build/reports/java25/r8-classpath.txt)',
        'test -f "$R8_JAR"'
      )
    {
        push @violations,
          'build-android.yml: Java 25 probe lacks AGP-resolved R8'
          if !defined($probe) || index( $probe, $required ) < 0;
    }
    push @violations,
      'build-android.yml: Java 25 probe must not scan caches or SDKs'
      if defined($probe) && $probe =~ /\bfind\s/x;
    for my $required (
q{mapfile -t dex_entries < <(grep -E '^classes([0-9]+)?\.dex$' <<<"$listing")},
        q{diff -u "$expected_jni" "$actual_jni"},
        q{diff -u "$expected_irc" "$actual_jni"},
        q{check-android-jni-symbols.pl --irc},
        q{lib/arm64-v8a/libopeni2pd_irc.so},
        q{strings "$dex_file" > "$strings_out"},
q{grep -Eq 'java/lang/Record|ObjectMethods|SwitchBootstraps|MatchException'},
        q{--require-unit-tests --require-applications},
        q{--require-saf-broker --require-device-tests --require-applications}
      )
    {
        push @violations,
'build-android.yml: APK verification lacks all-DEX or JNI-export contract'
          if index( $text, $required ) < 0;
    }
    return @violations;
}

# Inventory complete call lines rather than sharing a spelling across
# processes or allowing a second call to satisfy a missing deadline.
sub windows_process_wait_errors {
    my ( $source, $context, @expected ) = @_;
    my @violations;
    my %wait_roles = map { $_ => 0 } @expected;
    for my $wait_line ( $source =~ /^([^\n]*WaitForExit[^\n]*)$/mgx ) {
        $wait_line =~ s/\A\s+|\s+\z//gx;
        if ( exists $wait_roles{$wait_line} ) {
            ++$wait_roles{$wait_line};
        }
        else {
            push @violations,
              "build-windows.yml: $context has an unreviewed process wait";
        }
    }
    push @violations,
      "build-windows.yml: $context process wait inventory changed"
      if grep { $_ != 1 } values %wait_roles;
    return @violations;
}

sub windows_startup_command_errors {
    my ($windows) = @_;
    my @violations;
    my $step_title = '- name: Capture bounded router loader and entry evidence';
    my ($step) =
      $windows =~ /([ ]{6}\Q$step_title\E\n.*?)(?=[ ]{6}-[ ]name:)/sx;
    return 'build-windows.yml: missing startup diagnostic step'
      unless defined $step;
    my $write_commands = q{| Set-Content -Encoding ascii $commands};
    my ($commands) =
      $step =~ /[ ]{10}\@\(\n(.*?)[ ]{10}\) [ ] \Q$write_commands\E/sx;
    my @expected = (
        q{.echo OPENI2PD_LOADER},
q{sxe -c ".echo OPENI2PD_STARTUP_EXCEPTION; .lastevent; ln @rip; k 20; q" av},
q{sxe -c ".echo OPENI2PD_STARTUP_EXCEPTION; .lastevent; ln @rip; k 20; q" 0xc0000142},
        q{bu user32!MessageBoxA ".echo OPENI2PD_MODAL; ? @$ra; k 20; q"},
        q{bu user32!MessageBoxW ".echo OPENI2PD_MODAL; ? @$ra; k 20; q"},
        q{bp @$exentry ".echo OPENI2PD_ENTRY; ln @rip; k 20; g"},
        'g',
    );
    my @actual =
      defined($commands)
      ? map { /^\s*'([^']*)'\s*,?\s*$/x ? $1 : 'INVALID' }
      split /\n/x, $commands
      : ();
    push @violations,
      'build-windows.yml: startup diagnostics may print code locations only'
      unless join( "\n", @actual ) eq join( "\n", @expected );

    for my $required (
        q{if: ${{ always() && steps.candidate.outcome == 'success' && inputs.heap_diagnostics }}},
        q{$debugger.WaitForExit(20000)},
        q{& taskkill.exe /PID $debugger.Id /T /F},
q{$debugArguments = @('-G', '-noshell', '-logo', "`"$log`"", '-cf', "`"$commands`"", "`"$binary`"", '--version')},
      )
    {
        push @violations,
          'build-windows.yml: missing bounded startup diagnostic contract'
          if index( $step, $required ) < 0;
    }
    my ($ctest) =
      $windows =~ /([ ]{6}-[ ]name:[ ]Run[ ]CTest\n.*?)(?=[ ]{6}-[ ]name:|\z)/sx;
    push @violations,
      'build-windows.yml: startup diagnostics must preserve CTest'
      if !defined $ctest
      || index( $ctest,
        q{if: ${{ always() && steps.msys2_build.outcome == 'success' }}} ) < 0;
    push @violations, 'build-windows.yml: missing startup diagnostic artifact'
      unless $windows =~ /^\s*build-output\/startup-debugger\s*$/mx;
    return @violations;
}

sub windows_crash_command_errors {
    my ($windows) = @_;
    my @violations;
    my $debug_arguments =
q{$debugArguments = @('-G', '-noshell', '-lines', '-y', "`"$symbols`"", '-logo', "`"$log`"", '-cf', "`"$commands`"", "`"$binary`"")};
    my $supervisor_test  = 'test-privsep-windows-supervisor';
    my $supervisor_image = "build-msvc/tests/Release/$supervisor_test.exe";
    push @violations,
      'build-windows.yml: missing bounded worker initialization diagnostic'
      if $windows !~ /^ \s* \Q$debug_arguments\E \s* $/mx
      || $windows !~ / foreach [ ] \(\$test [ ] in [ ] \@\(
                           [^)]* '\Q$supervisor_test\E' \s* \)\) /x
      || $windows !~ /^ \s* \Q$supervisor_image\E \s* $/mx
      || index( $windows, q{$debugger.WaitForExit(120000)} ) < 0;
    push @violations,
      'build-windows.yml: crash marker must fail the diagnostic step'
      if index( $windows,
        q{Select-String -Path $log -Pattern '^OPENI2PD_CRASH\s*$' -Quiet} ) < 0
      || index( $windows, q{$failures += "$test debugger exception"} ) < 0
      || index( $windows, q{$failures += "$test missing debugger log"} ) < 0
      || index(
        $windows,
        q{Select-String -Path $log -Pattern '^OPENI2PD_HEAP_ARMED\s*$' -Quiet}
      ) < 0
      || index( $windows,
        q{$failures += "$test debugger commands did not arm"} ) < 0;
    push @violations, windows_exception_command_errors($windows);
    return @violations;
}

sub windows_exception_command_lines {
    my ($windows) = @_;
    my @commands;
    my $inside = 0;
    for my $line ( split /\n/x, $windows ) {
        $line =~ s/\A\s+|\s+\z//gx;
        if ( !$inside ) {
            $inside = 1 if $line eq q{@'};
            next;
        }
        return ( 1, @commands )
          if $line eq q{'@ | Set-Content -Encoding ascii $commands};
        push @commands, $line;
    }
    return ( 0, @commands );
}

# A standalone resume transfers control before subsequent lines can arm.
sub windows_resume_errors {
    my ( $probe_mode, @lines ) = @_;
    my @violations;
    push @violations, 'build-windows.yml: debugger requires one final resume'
      unless @lines && $lines[-1] eq 'g' && ( grep { $_ eq 'g' } @lines ) == 1;
    push @violations,
      'build-windows.yml: heap diagnostics must arm before resuming'
      if !$probe_mode
      && join( "\n", @lines ) !~ /\n\.echo[ ]OPENI2PD_HEAP_ARMED\ng\z/x;
    return @violations;
}

sub windows_exception_event_errors {
    my ( $line, $events, $seen, $allowed ) = @_;
    my ( $body, $event ) = $line =~ /\A sxe \s+ -c \s+ "([^"]+)" \s+ (\S+) \z/x;
    return 'build-windows.yml: unsupported crash debugger line'
      unless defined $body && $events->{$event};
    $seen->{$event} = 1;
    my @violations;
    for my $command ( split /\s*;\s*/x, $body ) {
        push @violations,
          'build-windows.yml: crash diagnostics may print code locations only'
          unless $allowed->{$command};
    }
    return @violations;
}

# Validate each supplied exception-command block independently.
sub windows_exception_command_errors {
    my ( $windows, $probe_mode ) = @_;
    my @violations;
    my ( $closed, @lines ) = windows_exception_command_lines($windows);
    my %events = map { $_ => 1 } qw(av 0xc0000374 0xc0000409 0xc0000142);
    my %seen;

    # Only the nonce-free probe may inspect termination status. Exact
    # lines keep nested breakpoint commands outside the heap allowlist.
    my %probe_commands = map { $_ => 1 } (
        'sxn ibp',
q{sxe -c "bu ntdll!NtTerminateProcess \".if (@edx == 0xc0000142) { .echo OPENI2PD_PROBE_TERMINATION; ln @rip; ln @$ra; ub @$ra L20; kc 40; }; gc\"; g" cpr},
        q{sxn -c ".echo OPENI2PD_PROBE_EXIT; .lastevent" epr},
q{sxe -c ".echo OPENI2PD_PROBE_KERNELBASE; .reload /f kernelbase.dll; lmvm kernelbase; g" ld:kernelbase.dll}
    );
    my %probe_seen;
    my %allowed = map { $_ => 1 }
      ( '.echo OPENI2PD_CRASH', '.lastevent', 'ln @rip', 'kc 40', 'q' );
    push @violations, windows_resume_errors( $probe_mode, @lines );
    for my $line (@lines) {
        next if !length $line || $line eq 'g';
        next if !$probe_mode && $line eq '.echo OPENI2PD_HEAP_ARMED';
        if (
            $probe_mode
            && (   $line eq '.echo OPENI2PD_PROBE_ARMED'
                || $line eq 'lmvm ntdll' )
          )
        {
            $probe_seen{$line}++;
            next;
        }
        if ( $probe_mode && $probe_commands{$line} ) {
            $probe_seen{$line}++;
            next;
        }
        push @violations,
          windows_exception_event_errors( $line, \%events, \%seen, \%allowed );
    }
    push @violations, 'build-windows.yml: missing bounded crash command file'
      unless $closed && keys(%seen) == keys(%events);
    push @violations,
      'build-windows.yml: startup probe termination evidence missing'
      if $probe_mode
      && ( keys(%probe_seen) != 6 || grep { $_ != 1 } values %probe_seen );
    push @violations,
'build-windows.yml: startup probe must arm before the initial-break filter'
      if $probe_mode
      && index( join( "\n", @lines ), ".echo OPENI2PD_PROBE_ARMED\nsxn ibp\n" )
      != 0;
    return @violations;
}

sub windows_startup_probe_errors {
    my ($windows) = @_;
    my @violations;
    my $step_heading = '- name: Capture contained worker initialization';
    my ($probe) =
      $windows =~ /[ ]{6}\Q$step_heading\E\n(.*?)(?=[ ]{6}-[ ]name:|\z)/sx;
    return 'build-windows.yml: missing bounded startup probe'
      unless defined $probe;
    my $write_here_string = q{'@ | Set-Content -Encoding ascii $commands};
    my @command_files     = $windows =~ /^\s*\Q$write_here_string\E\s*$/mgx;
    my @debugger_launches = $windows =~ /Start-Process[ ]-FilePath[ ]\$cdb\b/gx;
    push @violations,
      'build-windows.yml: startup probe command-file inventory changed'
      unless @command_files == 2 && @debugger_launches == 3;
    my $arguments =
q{$probeArguments = @('-o', '-noshell', '-lines', '-y', "`"$symbols`"", '-logo', "`"$log`"", '-cf', "`"$commands`"", "`"$binary`"", '--diagnose-worker-initialization')};
    push @violations,
'build-windows.yml: startup probe must trace only the closed diagnostic mode'
      if index( $probe, $arguments ) < 0;
    my @child_lines = $windows =~ /^\s*(\$\w+[ ]=[ ]\@\([^\n]*'-o'[^\n]*)$/mgx;
    push @violations,
      'build-windows.yml: startup probe cannot trace authenticated workers'
      unless @child_lines == 1 && $child_lines[0] eq $arguments;

    # Each process owns a separate wait. A shared substring can remain
    # present after another receiver loses its deadline. Accept only the
    # closed source grammar below, once per role, including cleanup.
    push @violations,
      windows_process_wait_errors(
        $probe,
        'startup probe',
        q!if (-not $flagProcess.WaitForExit((Remaining-ProbeMilliseconds))) {!,
        q!if (-not $debugger.WaitForExit((Remaining-ProbeMilliseconds))) {!,
q!if (-not $process.WaitForExit(5000)) { throw 'startup probe cleanup deadline' }!
      );

    for my $required (
        q{if: ${{ always() && steps.msvc_tests.outcome == 'failure' }}},
        q{Get-FileHash -Algorithm SHA256 -Path $binary},
        q{$symbolCache = Join-Path $env:RUNNER_TEMP 'openi2pd-os-symbols'},
q{$symbols = (Split-Path -Parent $binary) + ';srv*' + $symbolCache + '*https://msdl.microsoft.com/download/symbols'},
        q{Select-String -Path $log -Pattern '^OPENI2PD_PROBE_ARMED\s*$' -Quiet},
        q{60000 - $probeClock.ElapsedMilliseconds},
        q{@('/i', $image, '+sls')},
        q{$restoreKey.SetValue('GlobalFlag', $savedFlag, $savedKind)},
        q{$restoreKey.DeleteValue('GlobalFlag', $false)},
        q{$savedKind = $key.GetValueKind('GlobalFlag')},
        q{taskkill.exe /PID $debugger.Id /T /F},
        q{Select-String -Path $log -Pattern '^OPENI2PD_CRASH\s*$' -Quiet},
q{Select-String -Path @($log, $consoleLog, $consoleError) -Pattern '^startup probe: exit=0\b' -Quiet},
        q{build-msvc/tests/Release/test-privsep-windows-supervisor.exe}
      )
    {
        push @violations,
          'build-windows.yml: startup probe evidence boundary missing'
          if index( $probe, $required ) < 0;
    }
    my $child_result =
      index( $probe, q{throw ('contained startup probe child exited '} );
    my $debugger_failure = index( $probe, q{if ($debugger.ExitCode -ne 0)} );
    push @violations,
'build-windows.yml: startup probe must classify a child result before the debugger exit'
      if $child_result < 0 || $debugger_failure < $child_result;
    push @violations, 'build-windows.yml: startup probe lacks retained artifact'
      unless $windows =~ /^\s*build-msvc\/startup-probe\s*$/mx;
    push @violations, windows_exception_command_errors( $probe, 1 );
    return @violations;
}

sub action_pin_errors {
    my ( $path, $text ) = @_;
    my @violations;
    for my $line ( split /\n/x, $text ) {
        next if $line     =~ /^\s*[#]/x;
        next unless $line =~ /^\s*(?:-\s+)?uses:\s*(\S+)/x;
        my $uses = $1;
        next if $uses =~ m{\A\./}x;
        my $segment = qr/[A-Za-z0-9_.-]+/x;
        if ( $uses !~ m{\A$segment/$segment(?:/$segment)*\@[0-9a-f]{40}\z}x ) {
            push @violations,
"$path: action reference must be pinned to a full 40-hex commit SHA: $uses";
        }
    }
    return @violations;
}

sub checkout_credential_errors {
    my ( $path, $text ) = @_;
    my @lines = split /\n/x, $text;
    my @violations;
    for my $index ( 0 .. $#lines ) {
        my $line = $lines[$index];
        next if $line =~ /^\s*[#]/x;
        next
          unless $line =~
          /^\s*(?:-\s+)?uses:\s*actions\/checkout\@[0-9a-f]{40}\b/x;
        my @settings;
        for my $next ( $index + 1 .. $#lines ) {
            my $setting = $lines[$next];
            next if $setting =~ /^\s*(?:[#]|$)/x;
            last if $setting =~ /^[ ]{0,7}\S/x;
            $setting =~ s/\A[ ]+//x;
            push @settings, $setting;
        }
        push @violations,
          "$path: actions/checkout must set persist-credentials: false"
          unless grep { $_ eq 'persist-credentials: false' } @settings;
        push @violations, "$path: supervisor checkout source changed"
          unless reviewed_checkout( $path, join "\n", @settings );
    }
    return @violations;
}

# The checkout action defaults to the event commit. Keep other repositories
# and historical comparison trees in their own reviewed subdirectories.
sub reviewed_checkout {
    my ( $file, $inputs ) = @_;
    my $end = 'persist-credentials: false';
    my $default = "with:\n$end";
    return $inputs eq "with:\nfetch-depth: 0\n$end"
      if $file eq 'agent-maintenance.yml';
    if ( $file eq 'build-windows.yml' ) {
        my $candidate = q{ref: ${{ inputs.source_ref || github.sha }}};
        my $workflow  = q{ref: ${{ github.sha }}};
        my $action = 'sparse-checkout: .github/actions/stage-candidate';
        return $inputs eq "with:\n$candidate\n$end"
          || $inputs eq "with:\n$workflow\npath: .workflow-stage\n$action\n$end";
    }
    return 1 if $inputs eq $default;
    if ( $file eq 'build-android.yml' ) {
        my $commit = q{ref: ${{ env.VCPKG_COMMIT }}};
        return $inputs eq
          "$default\nrepository: microsoft/vcpkg\n$commit\npath: .ci-vcpkg";
    }
    if ( $file eq 'release-preparation.yml' ) {
        my $baseline = '089cd1795af0a3ed90bff25fcda3a1b0bda32d08';
        return $inputs eq "with:\nref: $baseline\npath: source-baseline\n$end";
    }
    return 0;
}

sub permission_errors {
    my ( $path, $text ) = @_;
    my @violations;
    my $scope = qr/[A-Za-z0-9_-]+/x;
    my $key   = qr/(?:$scope|['"]$scope['"])/x;
    my $write = qr/(?:write|['"]write['"])/x;
    ( my $active = $text ) =~ s/^[ \t]*[#].*$//mgx;
    push @violations, "$path: write GitHub Actions permissions are forbidden"
      if $active =~ /\bpermissions\s*:\s*write-all\b/x
      || $active =~ /^\s*[A-Za-z0-9_-]+\s*:\s*write\s*$/mx
      || $active =~ /\bpermissions\s*:\s*\{[^\r\n\}]*\bwrite-all\b/x
      || $active =~
      /\bpermissions\s*:\s*\{[^\r\n\}]*$key\s*:\s*$write(?=\s|,|\})/x;
    if (   $path !~ m{[\\/]}x
        && $path ne 'reusable-supervisor.yml'
        && $active !~ /^permissions:\n[ ]{2}contents:[ ]read\b/mx )
    {
        push @violations,
          "$path: workflow must declare top-level contents: read permission";
    }
    return @violations;
}

sub workflow_metadata_errors {
    my ( $file, $text ) = @_;
    my @violations;
    push @violations, "$file: workflow missing YAML document marker ---"
      unless $text =~ /^---[ \t]*$/mx;
    my ($concurrency) = $text =~ /^concurrency:\n((?:[ ]{2}[^\n]*\n)*)/mx;
    push @violations, "$file: workflow must declare non-cancelling concurrency"
      if !defined $concurrency
      || $concurrency !~ /^[ ]{2}cancel-in-progress:[ ]+false[ \t]*$/mx;
    my $blocks = job_blocks( [ split /\n/x, $text ] );
    for my $job ( sort keys %{$blocks} ) {
        my $block = $blocks->{$job};
        # A call job cannot supply a runner timeout. Check the runner
        # jobs in the called workflow instead.
        my $local_call = qr{\./\.github/workflows/reusable-}x;
        next if $block =~ m{^[ ]{4}uses:[ ]${local_call}[\w.-]+\.ya?ml$}mx;
        push @violations, "$file: job '$job' must declare timeout-minutes"
          unless $block =~ /^[ ]{4}timeout-minutes:[ ]*[1-9][0-9]*[ \t]*$/mx;
    }
    return @violations;
}

sub security_workflow_errors {
    my ( $security, $blocks ) = @_;
    my @violations;
    $security //= q{};
    $blocks   //= {};
    my $job = $blocks->{'dependency-review'} // q{};
    push @violations, 'security.yml: missing dependency-review job'
      unless length $job;
    for my $required (
        'name: Resolve review revision inputs to full commit SHAs',
        'id: review_refs',
        'git check-ref-format --allow-onelevel "$value"',
        'git rev-parse --verify --quiet "${value}^{commit}"',
        'git -c http.lowSpeedLimit=1000',
        'fetch --no-tags --depth=1 origin',
        'base-ref: ${{ steps.review_refs.outputs.base_sha }}',
        'head-ref: ${{ steps.review_refs.outputs.head_sha }}',
        'full 40-character lowercase SHA',
        'does not resolve to a commit'
      )
    {
        push @violations,
          "security.yml: dependency review resolver missing $required"
          if index( $job, $required ) < 0;
    }
    push @violations,
      'security.yml: dependency review must not pass raw base_ref'
      if index( $job, 'base-ref: ${{ inputs.base_ref }}' ) >= 0;
    push @violations,
      'security.yml: dependency review must not pass raw head_ref'
      if index( $job, 'head-ref: ${{ inputs.head_ref }}' ) >= 0;
    return @violations;
}

sub publish_command_errors {
    my ( $path, $text ) = @_;
    my @violations;

    # Join shell and PowerShell continuations before scanning so a
    # publication command split across physical lines cannot hide.
    ( my $joined = $text ) =~ s/\\\r?\n[ \t]*/ /gx;
    $joined =~ s/`\r?\n[ \t]*/ /gx;
    my $push    = qr/(?:git|docker|podman)\s+push|gh\s+release/x;
    my $repo    = qr/twine\s+upload|aptly\s+[^\n]*\bpublish\b/x;
    my $package = qr/(?:npm|yarn|pnpm|gem|cargo)\s+publish/x;
    my $other   = qr/osc\s+(?:commit|submit)|mvn\s+deploy|skopeo\s+copy|dput/x;
    for my $line ( split /\n/x, $joined ) {
        next if $line =~ /^\s*[#]/x;
        ( my $active = $line ) =~ s/\s+#.*$//x;
        if ( $active =~ /\b(?:$push|$repo|$package|$other)\b/x ) {
            push @violations,
              "$path: automatic package/repository publication is forbidden";
        }
    }
    return @violations;
}

sub run_input_interpolation_errors {
    my ( $path, $text ) = @_;
    my @lines = split /\n/x, $text;
    my @violations;
    my $interpolation = qr/ \$\{\{\s*(?:inputs\.|github\.event\.inputs\.) /x;
    my $indicator     = qr/(?:[+-][1-9]?|[1-9][+-]?)/x;
    my $block_header =
      qr/^([ \t]*)(?:-[ \t]+)?run:[ \t]*[>|]$indicator?(?:[ \t]+[^\n]*)?$/x;
    my ( $in_run, $run_indent ) = ( 0, 0 );
    for my $line (@lines) {
        if ($in_run) {
            if ( $line !~ /^\s*$/x ) {
                my ($padding) = $line =~ /^([ \t]*)/x;
                if ( length($padding) <= $run_indent ) {
                    $in_run = 0;
                }
            }
            if ($in_run) {
                if (   $line !~ /^\s*[#]/x
                    && $line =~ $interpolation )
                {
                    push @violations,
                      "$path: run command must not interpolate inputs directly";
                }
                next;
            }
        }
        next if $line =~ /^\s*[#]/x;
        if ( $line =~ $block_header ) {
            $in_run     = 1;
            $run_indent = length $1;
            next;
        }
        if ( $line =~ /^\s*(?:-\s+)?run:\s*(.+)$/x ) {
            if ( $1 =~ $interpolation ) {
                push @violations,
                  "$path: run command must not interpolate inputs directly";
            }
        }
    }
    return @violations;
}

sub required_workflow_errors {
    my ( $dir, $texts, $blocks_for ) = @_;
    my @violations;
    my %required = (
        'build-unix-ports.yml' => [qw(freebsd netbsd darwin)],
        'debian-derivatives.yml' =>
          [qw(debian-derivatives debian-upgrade-lifecycle piuparts)],
        'arch-artix.yml'               => [qw(arch-artix arch-clean-chroot)],
        'apparmor-reproducibility.yml' => [qw(apparmor debian-reproducibility)],
        'rpm-distribution.yml'         => [
            qw(vm-capability rpm-build selinux-policy
              mock-build fedora-vm-validation fedora-atomic-vm)
        ],
        'packaging.yml' => [
            qw(service-contracts service-install-matrix
              static-musl container-image debian)
        ],
        'homebrew-formula.yml'   => [qw(formula-linux)],
        'packaging-metadata.yml' => [qw(metadata)],
    );
    for my $file ( sort keys %required ) {
        if ( !exists $texts->{$file} ) {
            push @violations, "$file: missing required workflow";
            next;
        }
        for my $job ( @{ $required{$file} } ) {
            if ( !exists $blocks_for->{$file}{$job} ) {
                push @violations, "$file: missing required job '$job'";
            }
        }
    }
    return @violations;
}

sub packaging_contract_errors {
    my ( $texts, $blocks_for ) = @_;
    my @violations;
    my $contracts = $blocks_for->{'packaging.yml'}{'service-contracts'} // q{};
    for my $required (
        'perl tools/scripts/check-workflows.pl',
        'perl scripts/packaging/check-packaging-inventory.pl',
        'perl tools/scripts/update-packaging-metadata.pl --check',
        'perl tools/scripts/check-doc-links.pl',
        'perl tools/scripts/check-doc-nav.pl',
        'perl tools/scripts/check-shell-policy.pl',
        'apparmor_parser -Q -T',
        'contrib/apparmor/usr.bin.i2pd',
        'contrib/apparmor/usr.bin.i2pd-tui',
        'contrib/apparmor/docker-i2pd',
        'bash -n',
        'contrib/arch/*/PKGBUILD',
        'contrib/artix/*/PKGBUILD',
      )
    {
        push @violations,
"packaging.yml: service-contracts missing checker/shell validation: $required"
          if index( $contracts, $required ) < 0;
    }
    for my $helper (
        qw(contrib/ci/prepare-source-archive.sh
        contrib/ci/finalize-artifacts.sh
        contrib/ci/debian-derivative-test.sh
        contrib/ci/arch-build-test.sh
        contrib/ci/apparmor-validation.sh
        contrib/ci/unix-port-test.sh
        contrib/ci/linux-worker-tests.sh
        contrib/ci/reproducibility-compare.sh)
      )
    {
        push @violations,
"packaging.yml: service-contracts shellcheck list missing helper: $helper"
          if index( $contracts, $helper ) < 0;
    }
    my $matrix = $blocks_for->{'packaging.yml'}{'service-install-matrix'}
      // q{};
    for my $required (
'for manager in systemd openrc runit s6 s6-rc shepherd sysvinit dinit; do',
        'dinit)',
        'test -f "$prefix/etc/dinit.d/i2pd"',
        'test -f "$prefix/lib/sysusers.d/i2pd.conf"',
        'test -f "$prefix/lib/tmpfiles.d/i2pd.conf"',
        'for manager in upstart; do',
      )
    {
        push @violations,
"packaging.yml: service-install-matrix missing manager contract: $required"
          if index( $matrix, $required ) < 0;
    }
    push @violations,
      "packaging.yml: service-install-matrix must reject only upstart"
      if $matrix =~ /for[ ]manager[ ]in[ ]dinit[ ]upstart/x;
    return @violations;
}

sub boolean_input_default_false_errors {
    my ( $file, $text, $name ) = @_;
    my @violations;
    my ($body) = $text =~ /^[ ]{6}\Q$name\E:[ \t]*\n((?:[ ]{8}[^\n]*\n)+)/mx;
    if (   !defined $body
        || $body !~ /^[ ]{8}type:\s*boolean\s*$/mx
        || $body !~ /^[ ]{8}default:\s*false\s*$/mx )
    {
        push @violations,
          "$file: input '$name' must be boolean with default false";
    }
    return @violations;
}

sub rpm_contract_errors {
    my ( $texts, $blocks_for ) = @_;
    my @violations;
    my $rpm = $texts->{'rpm-distribution.yml'} // q{};
    return @violations unless length $rpm;
    for my $name (qw(run_vm run_atomic_vm atomic_tcg)) {
        push @violations,
          boolean_input_default_false_errors( 'rpm-distribution.yml',
            $rpm, $name );
    }
    push @violations, rpm_vm_errors($blocks_for);
    push @violations, rpm_build_errors($blocks_for);
    return @violations;
}

sub rpm_vm_errors {
    my ($blocks_for) = @_;
    my @violations;
    my $capability = $blocks_for->{'rpm-distribution.yml'}{'vm-capability'}
      // q{};
    for my $required (
        'kvm_present',     'cloud_vm_mode',
        'atomic_vm_ready', 'validation=capability-report-only',
        'fedora-vm-capability'
      )
    {
        push @violations,
"rpm-distribution.yml: vm-capability missing runner capability evidence: $required"
          if index( $capability, $required ) < 0;
    }
    my $cloud = $blocks_for->{'rpm-distribution.yml'}{'fedora-vm-validation'}
      // q{};
    if (   $cloud !~ /^[ ]{4}if:.*\(inputs\.run_vm\)[ ]\}\}$/mx
        || index( $cloud, 'vm-evidence/fedora-45/vm-capability.txt' ) < 0
        || index( $cloud, 'contrib/ci/fedora-vm-test.sh' ) < 0 )
    {
        push @violations,
"rpm-distribution.yml: Fedora Cloud VM job must be opt-in with capability evidence";
    }
    my $atomic = $blocks_for->{'rpm-distribution.yml'}{'fedora-atomic-vm'}
      // q{};
    if (
        $atomic !~ /^[ ]{4}if:.*\(inputs\.run_atomic_vm\)[ ]\}\}$/mx
        || index( $atomic, 'atomic-vm-evidence/fedora-45/vm-capability.txt' ) <
        0
        || index( $atomic, 'Require KVM access' ) < 0
        || index( $atomic, 'contrib/ci/fedora-atomic-vm-test.sh' ) < 0
        || index( $atomic, 'inputs.atomic_tcg' ) < 0
        || index( $atomic, 'quay.io/fedora/fedora-bootc:45@sha256:' ) < 0
        || index( $atomic,
            'quay.io/centos-bootc/bootc-image-builder:latest@sha256:' ) < 0
      )
    {
        push @violations,
"rpm-distribution.yml: Fedora Atomic VM job must be opt-in and require KVM unless atomic_tcg is enabled; bootc images must be pinned";
    }
    return @violations;
}

sub rpm_build_errors {
    my ($blocks_for) = @_;
    my @violations;
    my $rpm_build = $blocks_for->{'rpm-distribution.yml'}{'rpm-build'} // q{};
    for my $required (
        'contrib/ci/prepare-source-archive.sh dist',
        'dist/source-reproducibility.txt',
        'dist/BUILDINFO',
        'SOURCE_DATE_EPOCH',
        'SOURCE_REVISION',
        'SOURCE_SHA256_FILE',
        'SOURCE_ORIGIN=checked-out-commit-archive',
        'contrib/ci/fedora-rpm-build.sh',
      )
    {
        push @violations,
"rpm-distribution.yml: rpm-build missing source/date propagation: $required"
          if index( $rpm_build, $required ) < 0;
    }
    my $selinux = $blocks_for->{'rpm-distribution.yml'}{'selinux-policy'}
      // q{};
    if (   index( $selinux, 'tests/check-selinux-policy.cmake' ) < 0
        || index( $selinux, 'make -C contrib/selinux' ) < 0
        || index( $selinux, 'openi2pd.pp' ) < 0 )
    {
        push @violations,
"rpm-distribution.yml: SELinux job must compile the policy and run the static contract";
    }
    push @violations,
      "rpm-distribution.yml: rpm-build matrix must cover 44, 45 and rawhide"
      if $rpm_build !~ /release:\s*\[44,\s*45,\s*rawhide\]/x;

    return @violations;
}

sub homebrew_formula_contract_errors {
    my ($texts) = @_;
    my @violations;
    my $homebrew = $texts->{'homebrew-formula.yml'} // q{};
    return @violations unless length $homebrew;
    for my $required (
        'perl tools/scripts/update-packaging-metadata.pl --check',
        '--tap-formula "$HOMEBREW_TAP_DIR/Formula/openi2pd.rb"',
        'brew style daviduhden/openi2pd/openi2pd',
        'brew audit --strict --online daviduhden/openi2pd/openi2pd',
        'brew install --build-from-source daviduhden/openi2pd/openi2pd',
        'brew test openi2pd',
        'brew linkage --test openi2pd',
        'brew services info openi2pd',
        'inputs.build_bottles',
        'name: Upload Homebrew source bottles (never published)',
        'config_dir="$prefix/etc/i2pd"',
        'certs_dir="$keg/share/i2pd/certificates"',
      )
    {
        push @violations,
"homebrew-formula.yml: formula maintenance contract missing '$required'"
          if index( $homebrew, $required ) < 0;
    }
    for my $forbidden (
        'etc/openi2pd',   'var/lib/openi2pd',
        'share/openi2pd', 'var/log/openi2pd'
      )
    {
        push @violations,
"homebrew-formula.yml: formula must not accept noncanonical path '$forbidden'"
          if index( $homebrew, $forbidden ) >= 0;
    }
    return @violations;
}

sub packaging_metadata_contract_errors {
    my ($texts) = @_;
    my @violations;
    my $metadata = $texts->{'packaging-metadata.yml'} // q{};
    return @violations unless length $metadata;
    for my $required (
        'perl tools/scripts/update-packaging-metadata.pl --check',
        'perl tools/scripts/update-packaging-metadata.pl "${args[@]}"',
        '--write',
        '--changelog-date',
        'if: ${{ !inputs.write }}',
        'TARGET_VERSION must match debian/changelog',
        'android/app/build.gradle',
        'did not round-trip',
        'git add -N -- "${untracked[@]}"',
        "':(exclude)metadata-out'",
        'git diff --binary > metadata-out/packaging-metadata.patch',
        'cmake -DPROJECT_ROOT="$PWD" -P tests/check-packaging.cmake',
        'inputs.version',
        'inputs.source_sha256',
        'inputs.changelog_date',
        'name: packaging-metadata-output',
      )
    {
        push @violations,
"packaging-metadata.yml: metadata maintenance contract missing '$required'"
          if index( $metadata, $required ) < 0;
    }
    push @violations,
      "packaging-metadata.yml: metadata export must not commit or push"
      if $metadata =~ /^\s*(?:git\s+commit|git\s+push)\b/mx;
    return @violations;
}

sub packaging_workflow_contract_errors {
    my ($texts) = @_;
    my @violations;
    my %required = (
        'debian-derivatives.yml' => [
            qw(contrib/ci/prepare-source-archive.sh
              contrib/ci/debian-derivative-test.sh
              contrib/ci/finalize-artifacts.sh)
        ],
        'arch-artix.yml' => [
            qw(contrib/ci/prepare-source-archive.sh
              contrib/ci/arch-build-test.sh
              contrib/ci/finalize-artifacts.sh)
        ],
        'apparmor-reproducibility.yml' => [
            qw(contrib/ci/prepare-source-archive.sh
              contrib/ci/apparmor-validation.sh
              /ci/debian-derivative-test.sh
              contrib/ci/reproducibility-compare.sh)
        ],
    );
    my %tokens = (
        'debian-derivatives.yml' => [
            'debian:stable',
            'debian-stable-clients',
            'debian-stable-openpgp',
            'debian-testing-openpgp',
            'debian-stable-otr',
            'profiles: "pkg.i2pd.mail pkg.i2pd.irc"',
            'profiles: "pkg.i2pd.mail pkg.i2pd.openpgp"',
            'profiles: "pkg.i2pd.mail pkg.i2pd.irc pkg.i2pd.otr"',
            '-e DEB_BUILD_PROFILES',
            'debian:testing',
            'debian:unstable',
            'devuan/devuan:stable',
            'devuan/devuan:testing',
            'devuan/devuan:unstable',
            'ubuntu:24.04',
            'ubuntu:26.04',
            'ubuntu:26.10',
            'actions: read',
            'run_ubuntu_upgrade_lifecycle',
            'ubuntu-upgrade-lifecycle',
            'autopkgtest: "1"',
            'SOURCE_DATE_EPOCH',
            'SOURCE_REVISION',
            'SOURCE_ARCHIVE',
            'SOURCE_SHA256_FILE',
            'I2PD_VERSION',
            'GITHUB_SHA',
            'MODE: upgrade-lifecycle',
            'inputs.run_upgrade_lifecycle',
            'piuparts',
            'debootstrap',
            '--distribution',
            '--no-upgrade-test',
            'inputs.run_piuparts',
            'inputs.piuparts_distribution',
            'name: deb-${{ matrix.id }}',
            'name: deb-debian-upgrade-lifecycle'
        ],
        'arch-artix.yml' => [
            'archlinux:base-devel',
            'artixlinux/artixlinux:base-openrc',
            'artixlinux/artixlinux:base-runit',
            'artixlinux/artixlinux:base-s6',
            'artixlinux/artixlinux:base-dinit',
            'contrib/arch/openi2pd',
            'contrib/arch/openi2pd-git',
            'contrib/artix/openi2pd',
            'contrib/artix/openi2pd-git',
            'contrib/artix/openi2pd-openrc',
            'contrib/artix/openi2pd-runit',
            'contrib/artix/openi2pd-s6',
            'contrib/artix/openi2pd-dinit',
            'HOST_UID',
            'HOST_GID',
            'INIT_SYSTEM',
            'RECIPE_DIRS',
            'VALIDATE_UPGRADE',
            'BUILD_MODE: clean-chroot',
            '--privileged',
            'inputs.run_clean_chroot',
            'SOURCE_DATE_EPOCH',
            'SOURCE_REVISION',
            'SOURCE_ARCHIVE',
            'SOURCE_SHA256_FILE',
            'I2PD_VERSION',
            'GITHUB_SHA',
            'name: pkg-${{ matrix.id }}',
            'name: pkg-arch-clean-chroot'
        ],
        'apparmor-reproducibility.yml' => [
            'apparmor-out',
            'repro-a/out',
            'repro-b/out',
            'repro-out',
            'diffoscope',
            'MODE=repro-build',
            'SOURCE_DATE_EPOCH',
            'SOURCE_REVISION',
            'SOURCE_ARCHIVE',
            'SOURCE_SHA256_FILE',
            'I2PD_VERSION',
            'GITHUB_SHA',
            'HOST_UID',
            'HOST_GID',
            'name: apparmor-profiles-report',
            'name: reproducibility-debian',
            'name: reproducibility-source-archive'
        ],
    );
    for my $file ( sort keys %tokens ) {
        my $text = $texts->{$file} // q{};
        for my $token ( @{ $required{$file} // [] }, @{ $tokens{$file} } ) {
            if ( index( $text, $token ) < 0 ) {
                push @violations,
                  "$file: packaging workflow contract missing '$token'";
            }
        }
        my @digests = $text =~ /\@sha256:[0-9a-f]{64}/gx;
        my $minimum =
            $file eq 'debian-derivatives.yml' ? 8
          : $file eq 'arch-artix.yml'         ? 5
          :                                     2;
        if ( scalar(@digests) < $minimum ) {
            push @violations,
              "$file: reviewed container image digest inventory is incomplete";
        }
    }
    return @violations;
}

=head1 NAME

check-workflows.pl - enforce manual-only GitHub Actions policies

=head1 SYNOPSIS

    perl tools/scripts/check-workflows.pl

No arguments. The script locates the repository from its own path, so it must
stay at F<tools/scripts/check-workflows.pl> inside a checkout; a relocated copy
aborts because the workflow directory cannot be opened.

=head1 DESCRIPTION

Read-only contract check for everything under F<.github/workflows/> and the
composite action files under F<.github/actions/>:

=over 4

=item *

an F<on:> block is required. Entry workflows, including
F<agent-maintenance.yml>, must declare only C<workflow_dispatch>. A dedicated
F<reusable-*.yml> workflow may declare only C<workflow_call> and must be
referenced by a manual C<workflow_dispatch> workflow; C<secrets: inherit> is
forbidden. Push, pull-request, schedule, repository-dispatch and other
automatic triggers fail the check;

=item *

C<continue-on-error> is refused at job and step level, because suppressing a
failure is not a valid way to make a lane green;

=item *

every C<ctest> invocation, in a workflow or in a composite action, must pass
C<-j>, C<--no-tests=error> and C<--output-junit>; C<-jN>, C<--parallel=N> and
the bare C<--parallel> spelling satisfy the concurrency requirement. C<-N> and
C<--print-labels> are exempt because they only list tests or labels and never
execute a selection. C<continue-on-error> is likewise refused in both.

=item *

run blocks in every supported block-scalar form (C<|>, C<|->, C<|+>, C<|2>,
C<|2->, C<E<gt>> and C<E<gt>->) and inline commands must not interpolate
C<inputs.*> or C<github.event.inputs.*> directly; values cross the boundary
through typed environment variables. Inline write permission mappings such as
C<permissions: { contents: write }> are refused, and publication commands
split over shell or PowerShell continuations are still rejected.

=item *

workflow files must keep the C<---> document marker, a non-cancelling
top-level C<concurrency> block (C<cancel-in-progress: false>) and an explicit
C<timeout-minutes> on every runner job. Local calls inherit the runner's
deadline from the reusable workflow. Composite action run steps must declare an
explicit C<shell>. The manual C<security.yml> dependency-review job must
validate and resolve both revision inputs to full commit SHAs with
C<git rev-parse>/bounded C<git fetch> before passing only those SHAs to the
action.

=item *

F<build-linux-openssl3.yml> and F<build-linux-openssl4.yml> must exist and
select the matching Homebrew C<openssl@3>/C<openssl@4> bottle. A pinned
source build (C<openssl.org/source>, C<OPENSSL_SHA256>, C<OPENSSL_PIN>) is
refused so the reduced Linux matrix cannot silently return to compiling
OpenSSL itself.

=item *

every C<inputs.NAME> reference must be declared by that workflow's own
C<on.workflow_dispatch.inputs> or C<on.workflow_call.inputs>. GitHub substitutes an empty value for an
undeclared input instead of rejecting the dispatch, so a stale reference
silently disables a job or removes its gate;

=item *

the lanes are split by concern and the owning workflow is pinned for
F<build-linux.yml> (C<install-components>, C<interop>, C<no-torrents>,
C<system-openssl-floor>), F<build-android.yml>
(C<android>, C<android-ui>) and F<validation.yml> (C<source-docs>,
C<skills-static>, C<perl-quality>, C<sanitizers>, C<fuzz-smoke>). A pinned
job that appears in another workflow fails, and F<build.yml>/F<fuzz.yml> must
not return. The expensive opt-in jobs C<android-ui> and C<perl-quality> must
keep referencing their C<android_ui>/C<perl_style> input gate.
F<validation.yml> C<skills-static> must run the compile-free Snark
interoperability contract directly, and the F<build-linux.yml> C<interop>
job must require Perl, select C<interop-static> and C<snark-interop-static>,
and list both in its exact CTest verdict guard.
The Linux floor job must link the cgo package without VCS stamping,
require the native peer-test symbol and upload the dispatch SHA.
Every manual entry must call C<reusable-supervisor.yml> with its own
file name before any checkout. The reusable workflow compares the
environment's reviewed entry and exact workflow and source revisions.
Every other entry job checks its successful result and attempt directly,
including the isolated signer. The checker accepts only listed input
conditions and checkout settings. Required reviewers and prevention of
self-review remain external prerequisites.

=item *

Windows jobs check the source commit after checkout. The Clang64 job uses
the compiled manual's artifact ID, producing attempt and SHA-256 before
loading the staging action from the workflow commit. The bundler requires
the reviewed main revision and allows a distinct source SHA only on Windows.
MSVC builds the pinned source's default targets in that case, applies
the same CTest filter and identifies both revisions in the job summary.

=item *

Android dependencies use vcpkg triplets C<arm64-android> and C<x64-android>.
Their Android ABI names remain C<arm64-v8a> and C<x86_64>, respectively.
The main job builds both triplets, checks each standalone split and
selects both ABIs during Lint. The optional emulator job selects x86_64.
Both jobs must use matching prefixes and repository overlays that pin
API 29 after including the upstream triplet. The checker reads those
overlay files without configuring CMake or running vcpkg.

=item *

the literal Windows crash command file must configure the three bounded
exception filters using only event descriptions, code symbols and function
names. Memory dumps, arguments, locals and unsupported commands are refused.
This text contract does not launch a debugger or establish runtime safety.

=back

=head1 FILE FORMAT

Workflows are scanned as text, not parsed as YAML: a third-party YAML module
would be a non-core dependency. Declare a single C<on:> key and a
single event in a two-space block or an inline list. A reusable call
requires a four-space C<uses:> job property with a literal local path.
Shell/backtick continuations are joined for command checks so a
C<ctest> call split over several lines is still seen as one command.
Checks apply separately to each literal invocation separated by
unquoted semicolons, pipes or ampersands. Quoted arguments remain
opaque. The checker does not evaluate nested shell programs.
Lines whose first non-blank character is C<#> are ignored. Job ids are read only
from the C<jobs:> mapping at two-space indentation, so a C<permissions:>
child such as C<contents: read> is never mistaken for a job.

=head1 OUTPUT AND EXIT STATUS

Each violation is printed on STDERR as C<< <file>: <message> >> and the script
exits 1. A clean run prints one summary line on STDOUT and exits 0. An
unreadable workflow directory or an empty workflow set aborts through C<die>.

=head1 DEPENDENCIES

Core Perl only (strict, warnings, File::Spec, FindBin, 5.016). The OpenBSD
base interpreter is sufficient.

=head1 SECURITY AND PORTABILITY

Read-only and offline: no workflow is dispatched, no token is read and no
network request is made. The check is platform-independent text processing.
