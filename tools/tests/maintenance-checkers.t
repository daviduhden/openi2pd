#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: maintenance checkers.
#
# Negative fixtures for the maintained static checkers. A checker that
# silently stopped detecting a broken link, an unlisted page or a
# missing JNI definition must fail this suite.
#
# Every fixture lives in a File::Temp tree; the real repository is never
# modified and no network or compiler is used.
#

use strict;
use warnings;
use 5.016;

use Carp qw(croak);
use File::Basename qw(dirname);
use File::Copy     qw(copy);
use File::Find     ();
use File::Path     qw(make_path);
use Cwd            qw(getcwd);
use File::Spec;
use File::Temp  qw(tempdir);
use FindBin     qw($Bin);
use IPC::Open3  qw(open3);
use Digest::SHA qw(sha256_hex);
use Errno       qw(ECHILD EINTR);
use JSON::PP;
use Test::More;

my $root = File::Spec->rel2abs(
    File::Spec->catdir( $Bin, File::Spec->updir, File::Spec->updir ) );

sub write_file {
    my ( $path, $contents ) = @_;

    # Fixtures are written into a fresh File::Temp tree. Create the
    # parent directory so nested layouts such as res/img/ work.
    my ( undef, $dir ) = File::Spec->splitpath($path);
    make_path($dir) unless -d $dir;

    # Preserve exact fixture bytes, including deliberate LF/CRLF cases.
    open my $fh, '>:raw', $path or die "open $path: $!\n";
    print {$fh} $contents;
    close $fh or die "close $path: $!\n";
    return;
}

sub run_checker {
    my ( $script, @args ) = @_;
    my $text = '';

    # STDERR is merged into STDOUT by passing a false error handle:
    # every checker writes its diagnostics to STDERR and its summary to
    # STDOUT, and the assertions below do not care which stream carried
    # the text.
    #
    # A single stream is also the only portable design here. Win32
    # select() accepts sockets only, so IO::Select on a pipe never
    # becomes readable there and the previous two-pipe drain silently
    # returned an empty capture on Windows.
    my $pid = open3( my $input, my $output, undef, $^X, $script, @args );
    close $input;
    binmode $output;

    # Read to EOF. A checker that never exits is bounded by the CTest
    # TIMEOUT registered for this suite.
    #
    # The fixture checkers are small and synchronous. A readiness-based
    # deadline would add a platform difference without protecting
    # anything else.
    while ( my $chunk = <$output> ) {
        $text .= $chunk;
    }
    close $output;
    my $waited;
    my $wait_error = 0;
    while (1) {
        $waited     = waitpid( $pid, 0 );
        $wait_error = 0 + $!;
        last if $waited == $pid;
        next if $waited == -1 && $! == EINTR;
        last;
    }
    my ( $code, $kind, $detail ) =
      decode_wait_status( $pid, $waited, $?, $wait_error );
    $text .= "run_checker: $kind ($detail)\n" if $kind ne 'exit';
    return ( $code, $text, $kind, $detail );
}

sub executable_available {
    my ($name) = @_;
    for my $directory ( File::Spec->path ) {
        next unless defined $directory && length $directory;
        my $candidate = File::Spec->catfile( $directory, $name );
        return 1 if -f $candidate && -x $candidate;
    }
    return 0;
}

sub run_command {
    my ( $program, @arguments ) = @_;
    my $pid = open3( my $input, my $output, undef, $program, @arguments );
    close $input;
    binmode $output;
    my $text = '';
    while ( my $chunk = <$output> ) {
        $text .= $chunk;
    }
    close $output;
    my $waited;
    my $wait_error = 0;
    while (1) {
        $waited     = waitpid( $pid, 0 );
        $wait_error = 0 + $!;
        last if $waited == $pid;
        next if $waited == -1 && $! == EINTR;
        last;
    }
    my ( $code, $kind, $detail ) =
      decode_wait_status( $pid, $waited, $?, $wait_error );
    $text .= "run_command: $kind ($detail)\n" if $kind ne 'exit';
    return ( $code, $text, $kind, $detail );
}

sub decode_wait_status {
    my ( $pid, $waited, $status, $wait_error ) = @_;
    return ( 255, 'waitpid-error', $wait_error ) if $waited == -1;
    return ( 255, 'waitpid-error', 0 )           if $waited != $pid;
    return ( 255, 'waitpid-error', 0 )           if $status < 0;

    # Perl documents $? as a Unix-style wait word on every host. Win32
    # supplies the shifted exit value but has no POSIX signal semantics;
    # its POSIX::WIF* stubs may throw when classifying a normal exit.
    my $signal = $status & 127;
    if ($signal) {
        return ( 255, 'abnormal',      $status ) if $^O eq 'MSWin32';
        return ( 255, 'waitpid-error', 0 )       if $signal == 127;
        return ( 128 + $signal, 'signal', $signal );
    }
    return ( $status >> 8, 'exit', 0 );
}

my $link_checker =
  File::Spec->catfile( $root, 'tools', 'scripts', 'check-doc-links.pl' );
my $nav_checker =
  File::Spec->catfile( $root, 'tools', 'scripts', 'check-doc-nav.pl' );
my $jni_checker = File::Spec->catfile( $root, 'android', 'tools',
    'check-android-jni-symbols.pl' );
my $locale_checker =
  File::Spec->catfile( $root, 'android', 'tools', 'check-android-locales.pl' );
my $javadoc_checker =
  File::Spec->catfile( $root, 'android', 'tools', 'check-android-javadoc.pl' );
my $doxygen_checker =
  File::Spec->catfile( $root, 'tools', 'scripts', 'check-doxygen-params.pl' );
my $i18n_checker =
  File::Spec->catfile( $root, 'i18n', 'check-i18n-catalogs.pl' );
my $shell_checker =
  File::Spec->catfile( $root, 'tools', 'scripts', 'check-shell-policy.pl' );

# Host-language inputs are data fixtures. Never execute their commands;
# only the source-only policy checker runs in the authorized CI suite.
sub shell_policy_fixtures {
    my $tmp      = tempdir( CLEANUP => 1 );
    my $source   = File::Spec->catfile( $tmp, 'probe.sh' );
    my @accepted = (
        "perl --version\n",
        "perl tools/helper.pl operand\n",
        "perl -c tools/helper.pl\n",
        "perl -cw tools/helper.pl\n",
        "perl -MEncode -I tree tools/helper.pl\n",
        "perl -MFile::Spec tools/helper.pl\n",
        "perl -i.perl tools/helper.pl\n",
        "grep perl settings.conf\n",
        "echo 'perl -e sample documentation'\n",
    );
    for my $sample (@accepted) {
        write_file( $source, $sample );
        my ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
        is( $code, 0,
            'host scanner accepts file-based or non-command operands' );
    }
    my @rejected = (
        "perl -e 'print 1'\n",
        "perl -we 'print 1'\n",
        "perl -npe 's/a/b/g'\n",
        "perl -MEncode -e 'print 1'\n",
        "/usr/bin/perl -E 'say 1'\n",
        "env MODE=fixture /usr/bin/perl -pe 's/a/b/g'\n",
        "env -S 'perl -we print'\n",
        "env --split-string='perl -e print'\n",
        "command -p perl -e 'print 1'\n",
        "\@perl -e source\n",
        "cmd /c perl -e source\n",
        "call perl -e source\n",
        "\"C:\\Perl\\bin\\perl.exe\" -e source\n",
        "perl -x host.sh\n",
        "perl -M'File::Spec; BEGIN {print 1}' tools/helper.pl\n",
        "perl -M 'File::Spec; BEGIN {print 1}' tools/helper.pl\n",
        "perl <<'PROGRAM'\nprint 1;\nPROGRAM\n",
        "printf source | perl\n",
        "perl -\n",
        "perl -c\n",
        "python3 -c 'print(1)'\n",
        "env /usr/bin/python3 -Ic 'print(1)'\n",
        "perl -e 'secret-inline-marker'\n",
    );
    for my $sample (@rejected) {
        write_file( $source, $sample );
        my ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
        is( $code, 1,
            'host scanner rejects inline or standard-input interpreter source'
        );
        like( $out, qr/probe[.]sh:1:/x,
            'host violation identifies the source location' );
        unlike( $out, qr/secret-inline-marker/x,
            'host diagnostic never echoes code operands' );
    }
    write_file( $source, "perl -c tools/helper.pl\n" );
    my $make = File::Spec->catfile( $tmp, 'Makefile' );
    for my $sample (
        '$(PERL) -we source',
        '$(PERL_EXECUTABLE) -e source',
        '$${PERL} -e source',
        '$(shell perl -e source)'
      )
    {
        write_file( $make, $sample . "\n" );
        my ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
        is( $code, 1,
'Make interpreter variables and command substitution retain source checks'
        );
    }
    write_file( $make, '$(PERL) -c tools/helper.pl' . "\n" );
    my $cmake = File::Spec->catfile( $tmp, 'CMakeLists.txt' );
    write_file( $cmake,
            'execute_process(COMMAND "${PERL_EXECUTABLE}"' . "\n"
          . ' -we "print 1")'
          . "\n" );
    my ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'host scanner covers multiline CMake interpreter arguments' );
    write_file( $cmake,
        'execute_process(COMMAND "${PERL_EXECUTABLE}" -c "${script}")' . "\n" );
    my $gradle = File::Spec->catfile( $tmp, 'build.gradle' );
    write_file( $gradle, "commandLine 'perl', '-we', 'print 1'\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1,
        'Gradle command argument arrays cannot embed interpreter source' );
    write_file( $gradle, "commandLine 'perl', '-c', 'helper.pl'\n" );
    my $markdown = File::Spec->catfile( $tmp, 'guide.md' );
    write_file( $markdown,
        "Documentation: perl -e is forbidden.\n```perl\nprint 1;\n```\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 0, 'prose and standalone Perl fences are not host commands' );
    write_file( $markdown, "```sh\nperl -e 'print 1'\n```\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'documentation shell fences obey the same embedding policy' );
    like( $out, qr/guide[.]md:2:/x,
        'documentation fence preserves original line numbers' );

    write_file( $markdown, "Plain documentation.\n" );
    my $yaml = File::Spec->catfile( $tmp, 'workflow.yml' );
    my $packages =
        "steps:\n  - uses: msys2/setup-msys2\@fixture\n"
      . "    with:\n      install: >-\n        perl\n        python\n"
      . "      pacboy: |\n        perl:p\n        ninja:p\n";
    write_file( $yaml, $packages );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 0, 'known MSYS package scalars are data, not stdin programs' );

    for my $command (
        "perl",
        "perl -e 'secret-yaml-marker'",
        "python3 -c 'secret-yaml-marker'"
      )
    {
        write_file( $yaml, $packages . "  - run: |\n      $command\n" );
        ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
        is( $code, 1, 'executable YAML remains subject to interpreter policy' );
        like( $out, qr/workflow[.]yml:11:/x,
            'masked metadata retains original executable line numbers' );
        unlike( $out, qr/secret-yaml-marker/x,
            'YAML policy diagnostic omits source operands' );
    }
    write_file( $yaml, "steps:\n  - run: perl\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'inline YAML bare interpreter still rejects stdin source' );
    like( $out, qr/workflow[.]yml:2:/x, 'inline YAML location is preserved' );
    my $bad_packages = $packages;
    $bad_packages =~ s/[ ]{8}perl\n/        perl -e 'secret-yaml-marker'\n/x;
    write_file( $yaml, $bad_packages );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'executable-looking package data is not masked' );
    like( $out, qr/workflow[.]yml:5:/x,
        'invalid package-data line is retained' );
    unlike( $out, qr/secret-yaml-marker/x,
        'package-data diagnostic omits operands' );
    my $unknown = $packages;
    $unknown =~ s{msys2/setup-msys2}{example/unrelated}x;
    write_file( $yaml, $unknown );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'package masking does not trust unrelated action schemas' );
    write_file( $yaml,
            "steps:\n  - uses: msys2/setup-msys2\@fixture\n"
          . "    with:\n      unknown:\n        install: >-\n          perl\n"
    );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'nested mappings cannot impersonate direct package inputs' );

    # Replace the deliberately invalid YAML from the previous negative case
    # so this fixture isolates PKGBUILD/shell-fragment scanning.
    write_file( $yaml, "steps:\n  - run: echo ok\n" );
    my $pkgbuild =
      File::Spec->catfile( $tmp, 'contrib', 'arch', 'openi2pd', 'PKGBUILD' );
    write_file( $pkgbuild,
        "pkgname=openi2pd\npkgver=4.1.0\nbuild() {\n  cmake -S . -B build\n}\n"
    );
    my $pkg_install =
      File::Spec->catfile( $tmp, 'contrib', 'ci', 'fragment.install' );
    write_file( $pkg_install, "#!/bin/bash\npost_install() {\n  true\n}\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 0,
        'PKGBUILD and shell fragments without interpreter source pass' );
    write_file( $pkgbuild,
        "pkgname=openi2pd\nbuild() {\n  python3 -c 'print(1)'\n}\n" );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'PKGBUILD is discovered and checked as a shell source' );
    like(
        $out,
        qr{contrib(?:/|\\)arch(?:/|\\)openi2pd(?:/|\\)PKGBUILD:3:}x,
        'PKGBUILD diagnostic preserves relative path and line number'
    );
    write_file( $pkgbuild,
        "pkgname=openi2pd\nbuild() {\n  perl -e 'secret-pkgbuild-marker'\n}\n"
    );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'PKGBUILD inline Perl source is rejected' );
    unlike( $out, qr/secret-pkgbuild-marker/x,
        'PKGBUILD diagnostic omits source operands' );
    write_file( $pkgbuild, "pkgname=openi2pd\n" );
    write_file( $pkg_install,
"#!/bin/bash\npost_install() {\n  python3 -c 'secret-install-marker'\n}\n"
    );
    ( $code, $out ) = run_checker( $shell_checker, '--root', $tmp );
    is( $code, 1, 'shell .install fragments follow interpreter policy' );
    like( $out, qr/fragment[.]install:3:/x,
        '.install fragment diagnostic identifies its source location' );
    unlike( $out, qr/secret-install-marker/x,
        '.install fragment diagnostic omits source operands' );
    unlink $pkgbuild, $pkg_install;
    return;
}
shell_policy_fixtures();

# Crash diagnostics must reject commands that expose process arguments
# or memory. Reproduce only the checker and its workflow inputs.
sub workflow_crash_fixtures {
    my ($fixture_root) = @_;
    my $tmp = tempdir( CLEANUP => 1 );
    for my $relative (
        '.github/workflows', '.github/actions',
        '.github/patches',   'contrib/ci/android',
        'contrib/ci/unix-port-test.sh',
        'tools/scripts/check-workflows.pl'
      )
    {
        File::Find::find(
            {
                no_chdir => 1,
                wanted   => sub {
                    return unless -f $File::Find::name;
                    my $path =
                      File::Spec->abs2rel( $File::Find::name, $fixture_root );
                    my $target = File::Spec->catfile( $tmp, $path );
                    make_path( dirname($target) );
                    copy( $File::Find::name, $target )
                      or BAIL_OUT("copy workflow fixture: $!");
                    return;
                },
            },
            File::Spec->catfile( $fixture_root, $relative )
        );
    }
    my $checker =
      File::Spec->catfile( $tmp, 'tools', 'scripts', 'check-workflows.pl' );
    my ( $code, $out ) = run_checker($checker);
    is( $code, 0,
        'current workflow crash commands expose code locations only' );
    supervisor_script_fixtures($tmp) if $code == 0;
    supervisor_fixtures( $tmp, $checker );
    linux_floor_workflow_fixtures( $tmp, $checker );
    android_workflow_fixtures( $tmp, $checker );
    stage_candidate_workflow_fixtures( $tmp, $checker );
    windows_workflow_fixtures( $tmp, $checker );
    openbsd_workflow_fixtures( $tmp, $checker );
    unix_port_fixtures( $tmp, $checker );
    crypto_workflow_fixtures( $tmp, $checker );
    validation_workflow_fixtures( $tmp, $checker );
    linux_build_action_fixtures( $tmp, $checker );
    agent_maintenance_workflow_fixtures( $tmp, $checker );
    security_workflow_fixtures( $tmp, $checker );
    reusable_workflow_fixtures( $tmp, $checker );
    packaging_workflow_fixtures( $tmp, $checker );
    return;
}

sub trigger_fixtures {
    my ( $checker, $caller, $source ) = @_;
    my $block = "on:\n  workflow_dispatch:";
    for my $case (
        [ 'on: [workflow_dispatch]',         q{} ],
        [ 'on: [workflow_dispatch, push]',   "unsupported trigger 'push'" ],
        [ "$block\n'on': workflow_dispatch", 'duplicate on: block' ],
        [ "$block\n  workflow_dispatch:",    'duplicate trigger' ],
        [ "$block\n  'push':",               'unsupported trigger syntax' ]
      )
    {
        my ( $replacement, $expected ) = @{$case};
        my $candidate = $source;
        ok(
            $candidate =~ s/\Q$block\E/$replacement/x,
            'replaced the caller trigger block'
        );
        write_file( $caller, $candidate );
        my ( $code, $out ) = run_checker($checker);
        is( $code, length($expected) ? 1 : 0, 'trigger policy enforced' )
          or diag("unexpected trigger fixture output:\n$out");
        like( $out, qr/\Q$expected\E/x, 'trigger diagnostic' )
          if length $expected;
    }
    write_file( $caller, $source );
    return;
}

sub resolver_script {
    my ($source) = @_;
    my $name     = q{Resolve review revision inputs to full commit SHAs};
    my $end      = qr/^[ ]{6}(?:-[ ]name:|uses:)|\z/mx;
    my ($step)   = $source =~ /^[ ]{6}-[ ]name:[ ]\Q$name\E\n(.*?)(?=$end)/msx;
    return if !defined $step;
    my ($body) = $step =~ /^[ ]{8}run:[ ]\|\n(.*)\z/msx;
    return $body;
}

sub security_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my $security =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'security.yml' );
    my $security_source = read_fixture_file($security);
    my ( $code, $out );
    my $resolved_base = q{base-ref: ${{ steps.review_refs.outputs.base_sha }}};
    my $raw_base      = q{base-ref: ${{ inputs.base_ref }}};
    my $raw           = $security_source;
    ok( $raw =~ s/\Q$resolved_base\E/$raw_base/x,
        'security fixture restores the raw dependency-review base input' );
    write_file( $security, $raw );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects raw dependency-review base_ref' );
    like(
        $out,
        qr/must[ ]not[ ]pass[ ]raw[ ]base_ref/x,
        'raw dependency-review input diagnostic is explicit'
    );
    write_file( $security, $security_source );

    my $script_text = resolver_script($security_source);
    ok( defined $script_text,
        'security workflow contains an extractable reference resolver' );
    if ( !defined $script_text ) {
        return;
    }
    $script_text =~ s/^[ ]{10}//mgx;

    my $ready =
         $^O ne 'MSWin32'
      && executable_available('git')
      && executable_available('bash');
  SKIP: {
        skip 'reference resolver fixture requires POSIX bash and git', 14
          unless $ready;
        my $fixture = tempdir( CLEANUP => 1 );
        my $repo    = File::Spec->catdir( $fixture, 'repo' );
        my $script  = File::Spec->catfile( $fixture, 'resolve.sh' );
        my $output  = File::Spec->catfile( $fixture, 'github-output.txt' );
        write_file( $script, $script_text );
        my ( $init_code, $init_out ) =
          run_command( 'git', 'init', '-q', $repo );
        BAIL_OUT("git init fixture failed: $init_out\n") if $init_code != 0;
        ( $code, $out ) =
          run_command( 'git', '-C', $repo, 'symbolic-ref',
            'HEAD', 'refs/heads/main' );
        BAIL_OUT("git symbolic-ref fixture failed: $out\n") if $code != 0;
        write_file( File::Spec->catfile( $repo, 'base.txt' ), "base\n" );
        ( $code, $out ) = run_command( 'git', '-C', $repo, 'add', 'base.txt' );
        BAIL_OUT("git add fixture failed: $out\n") if $code != 0;
        ( $code, $out ) = run_command(
            'git',                                '-C',
            $repo,                                '-c',
            'user.name=Maintenance Fixture',      '-c',
            'user.email=fixture@example.invalid', 'commit',
            '-q',                                 '-m',
            'base'
        );
        BAIL_OUT("git commit fixture failed: $out\n") if $code != 0;
        my ( $base_code, $base_out ) =
          run_command( 'git', '-C', $repo, 'rev-parse', 'HEAD' );
        BAIL_OUT("git rev-parse base failed: $base_out\n")
          if $base_code != 0;
        ( my $base_sha = $base_out ) =~ s/\s+\z//x;
        write_file( File::Spec->catfile( $repo, 'head.txt' ), "head\n" );
        ( $code, $out ) = run_command( 'git', '-C', $repo, 'add', 'head.txt' );
        BAIL_OUT("git add head fixture failed: $out\n") if $code != 0;
        ( $code, $out ) = run_command(
            'git',                                '-C',
            $repo,                                '-c',
            'user.name=Maintenance Fixture',      '-c',
            'user.email=fixture@example.invalid', 'commit',
            '-q',                                 '-m',
            'head'
        );
        BAIL_OUT("git commit head fixture failed: $out\n") if $code != 0;
        my ( $head_code, $head_out ) =
          run_command( 'git', '-C', $repo, 'rev-parse', 'HEAD' );
        BAIL_OUT("git rev-parse head failed: $head_out\n")
          if $head_code != 0;
        ( my $head_sha = $head_out ) =~ s/\s+\z//x;
        ( $code, $out ) =
          run_command( 'git', '-C', $repo, 'branch', 'review-head', $head_sha );
        BAIL_OUT("git branch fixture failed: $out\n") if $code != 0;
        ( $code, $out ) = run_command( 'git', '-C', $repo, 'branch',
            'ambiguity-probe', $head_sha );
        BAIL_OUT("git branch ambiguity fixture failed: $out\n")
          if $code != 0;
        ( $code, $out ) = run_command( 'git', '-C', $repo, 'tag',
            'ambiguity-probe', $head_sha );
        BAIL_OUT("git tag ambiguity fixture failed: $out\n")
          if $code != 0;
        ( $code, $out ) =
          run_command( 'git', '-C', $repo, 'branch', 'cafe', $head_sha );
        BAIL_OUT("git branch all-hex fixture failed: $out\n")
          if $code != 0;
        my $hex_branch = '0000000000000000000000000000000000000001';
        ( $code, $out ) =
          run_command( 'git', '-C', $repo, 'branch', $hex_branch, $head_sha );
        BAIL_OUT("git branch 40-hex fixture failed: $out\n")
          if $code != 0;

        my $resolve = sub {
            my ( $base_ref, $head_ref ) = @_;
            write_file( $output, '' );
            my $previous = getcwd();
            chdir $repo or die "chdir $repo: $!\n";
            local $ENV{BASE_REF}      = $base_ref;
            local $ENV{HEAD_REF}      = $head_ref;
            local $ENV{GITHUB_OUTPUT} = $output;
            my ( $result_code, $result_out ) = run_command( 'bash', $script );
            chdir $previous or die "restore cwd $previous: $!\n";
            return ( $result_code, $result_out, read_fixture_file($output) );
        };

        my ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, $base_sha );
        is( $result_code, 0, 'resolver accepts a full 40-hex commit SHA' );
        like(
            $produced,
            qr/\Abase_sha=\Q$base_sha\E\nhead_sha=\Q$base_sha\E\n\z/x,
            'resolved full SHA outputs are emitted'
        );

        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, 'review-head' );
        is( $result_code, 0, 'resolver accepts a short branch ref' );
        like(
            $produced,
            qr/\Abase_sha=\Q$base_sha\E\nhead_sha=\Q$head_sha\E\n\z/x,
            'short branch ref resolves to the full commit SHA'
        );

        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, 'cafe' );
        is( $result_code, 0, 'resolver accepts an all-hex short branch name' );
        like(
            $produced,
            qr/\Abase_sha=\Q$base_sha\E\nhead_sha=\Q$head_sha\E\n\z/x,
            'all-hex short branch resolves to the full commit SHA'
        );

        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, $hex_branch );
        is( $result_code, 0, 'resolver accepts a 40-hex branch name' );
        like(
            $produced,
            qr/\Abase_sha=\Q$base_sha\E\nhead_sha=\Q$head_sha\E\n\z/x,
            '40-hex branch resolves to the full commit SHA'
        );

        my $short_sha = substr( $base_sha, 0, 39 );
        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, $short_sha );
        isnt( $result_code, 0,
            'resolver rejects a malformed 39-character SHA' );
        like(
            $result_out,
            qr/full[ ]40-character[ ]lowercase[ ]SHA/x,
            'malformed SHA diagnostic is explicit'
        );

        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, 'unknown-review-ref' );
        isnt( $result_code, 0, 'resolver rejects an unresolved ref' );
        like(
            $result_out,
            qr/does[ ]not[ ]resolve[ ]to[ ]a[ ]commit/x,
            'unresolved ref diagnostic is explicit'
        );

        ( $result_code, $result_out, $produced ) =
          $resolve->( $base_sha, 'ambiguity-probe' );
        isnt( $result_code, 0, 'resolver rejects an ambiguous branch/tag ref' );
        like(
            $result_out,
            qr/ambiguous[ ]git[ ]ref/x,
            'ambiguous ref diagnostic is explicit'
        );
    }
    return;
}

sub reusable_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $workflows = File::Spec->catdir( $tmp, '.github', 'workflows' );
    my $reusable  = File::Spec->catfile( $workflows, 'reusable-probe.yml' );
    my $caller    = File::Spec->catfile( $workflows, 'probe-caller.yml' );
    write_file( $reusable,
            "---\nname: Probe\non:\n  workflow_call:\n"
          . "permissions:\n  contents: read\n"
          . "concurrency:\n  group: probe-\${{ github.ref }}\n"
          . "  cancel-in-progress: false\n"
          . "jobs:\n  probe:\n    runs-on: ubuntu-latest\n"
          . "    timeout-minutes: 5\n"
          . "    steps:\n      - run: echo probe\n" );
    my $approval = <<'APPROVAL';
    needs: supervisor
    if: ${{ needs.supervisor.result == 'success' && needs.supervisor.outputs.attempt == github.run_attempt }}
APPROVAL
    my $header =
        "---\nname: Probe caller\non:\n  workflow_dispatch:\n"
      . "permissions:\n  contents: read\n"
      . "concurrency:\n  group: probe-caller-\${{ github.ref }}\n"
      . "  cancel-in-progress: false\n"
      . "jobs:\n  supervisor:\n"
      . "    permissions: {}\n"
      . "    uses: ./.github/workflows/reusable-supervisor.yml\n"
      . "    with:\n      entry: probe-caller.yml\n\n";
    my $caller_text =
        $header . "  call:\n" . $approval
      . "    uses: ./.github/workflows/reusable-probe.yml\n";
    write_file( $caller, $caller_text );
    ( $code, $out ) = run_checker($checker);
    is( $code, 0, 'dedicated reusable workflow with a manual caller is valid' );
    # A missing stem must not turn a dispatchable workflow into an
    # exception to the reviewer gate.
    my $empty_stem = File::Spec->catfile( $workflows, 'reusable-.yml' );
    write_file( $empty_stem,
            "---\nname: Ungated\non:\n  workflow_dispatch:\n"
          . "permissions:\n  contents: read\n"
          . "concurrency:\n  group: unguarded\n  cancel-in-progress: false\n"
          . "jobs:\n  probe:\n    runs-on: ubuntu-latest\n"
          . "    timeout-minutes: 5\n    steps:\n      - run: echo probe\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'a malformed reusable filename does not bypass approval' );
    like( $out, qr/reusable-[.]yml:[ ]supervisor[ ]call/x,
        'the empty stem is treated as an ordinary entry point' );
    unlink $empty_stem or croak "unlink $empty_stem: $!";
    trigger_fixtures( $checker, $caller, $caller_text );

    my $orphan =
        $header . "  noop:\n" . $approval
      . "    runs-on: ubuntu-latest\n"
      . "    timeout-minutes: 5\n"
      . "    # uses: ./.github/workflows/reusable-probe.yml\n"
      . "    steps:\n      - run: echo noop\n";
    write_file( $caller, $orphan );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'orphaned reusable workflow is rejected' );
    my $missing = 'reusable workflow has no manual workflow_dispatch caller';
    like( $out, qr/\Q$missing\E/x,
        'orphan reusable diagnostic identifies its missing caller' );

    my $step =
        $caller_text
      . "  test:\n"
      . $approval
      . "    runs-on: ubuntu-latest\n    timeout-minutes: 5\n"
      . "    steps:\n      - run: ";
    write_file( $caller, $step . "ctest\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'bare inline CTest is an execution' );
    like(
        $out,
        qr/ctest[ ]invocation[ ]lacks[ ]--no-tests=error/x,
        'bare CTest lacks the nonempty selection guard'
    );
    like(
        $out,
        qr/ctest[ ]invocation[ ]lacks[ ]--output-junit/x,
        'bare CTest lacks JUnit evidence'
    );
    like(
        $out,
        qr/executing[ ]ctest[ ]invocation[ ]lacks[ ]-j/x,
        'bare CTest lacks the explicit concurrency flag'
    );

    my $valid =
      q{ctest -j 2 -R 'a|b' --no-tests=error --output-junit "a;b.xml"};
    write_file( $caller, $step . "ctest -N && $valid\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 0,
        'quoted separators and separate -N stay valid CTest arguments' );
    write_file( $caller,
        $step . q{ctest --no-tests=error --output-junit "out.xml"} . "\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'executing CTest needs -j' );
    like(
        $out,
        qr/executing[ ]ctest[ ]invocation[ ]lacks[ ]-j/x,
        'missing CTest concurrency diagnostic is explicit'
    );
    write_file( $caller,
            $step
          . q{ctest --parallel=2 --no-tests=error --output-junit "out.xml"}
          . "\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 0,
        'parallel long form satisfies the CTest concurrency contract' );

    for my $operand (
        q{""},        q{''},         '--verbose', '> log',
        q{},          '2>/dev/null', '2>&1',      '1>log',
        'report>log', '"report">log'
      )
    {
        my $command = "ctest.exe -j 1 --no-tests=error --output-junit $operand";
        write_file( $caller, $step . "$command\n" );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'JUnit needs a nonempty report path' );
        like(
            $out,
            qr/ctest[ ]invocation[ ]lacks[ ]--output-junit/x,
            'missing path is diagnosed on the Windows executable too'
        );
    }
    for my $commands (
        'ctest -N && ctest',
        "$valid;ctest",
        'ctest || ctest --print-labels',
        q{ctest -R 'probe -N other' | echo --no-tests=error}
      )
    {
        write_file( $caller, $step . "$commands\n" );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'each executing CTest needs its own options' );
        like(
            $out,
            qr/ctest[ ]invocation[ ]lacks[ ]--no-tests=error/x,
            'another command cannot supply the nonempty guard'
        );
        like(
            $out,
            qr/ctest[ ]invocation[ ]lacks[ ]--output-junit/x,
            'another command cannot supply the JUnit argument'
        );
    }

    for my $value ( 'inherit', q{'inherit'}, ">-\n      inherit" ) {
        write_file( $caller, $caller_text . "    secrets: $value\n" );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'reusable calls must not inherit secrets' );
        like( $out, qr/secrets:[ ]inherit[ ]is[ ]forbidden/x,
            'secrets inherit diagnostic is explicit' );
    }
    write_file( $caller, $caller_text . "    timeout-minutes: 5\n" );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'timeouts belong on runner jobs only' );
    like( $out, qr/timeout[ ]to[ ]its[ ]runner/x,
        'invalid timeout is diagnosed on a call job' );
    my $unknown = $caller_text;
    $unknown =~ s/reusable-probe[.]yml/reusable-missing.yml/x;
    write_file( $caller, $unknown );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'missing local reusable target is rejected' );
    like( $out, qr/call[ ]must[ ]name[ ]a[ ]local/x,
        'unresolved call diagnostic identifies the caller' );
    unlink $reusable, $caller or die "remove reusable workflow fixtures: $!\n";
    return;
}

# Exercise the exact shell guard only after the checker has accepted its
# literal body. Synthetic values replace the entire Actions environment.
sub supervisor_script_fixtures {
    my ($tmp) = @_;
    my $file = File::Spec->catfile( $tmp, '.github', 'workflows',
        'reusable-supervisor.yml' );
    my ( undef, $body ) = split /^[ ]{8}run:[ ]\|\n/mx,
      read_fixture_file($file), 2;
    ok( defined $body, 'extract the reviewed supervisor command' );
    return if !defined $body;
    $body =~ s/^[ ]{10}//mgx;
    my $script = File::Spec->catfile( $tmp, 'review.sh' );
    my $output = File::Spec->catfile( $tmp, 'review-output.txt' );
    write_file( $script, $body );
    my $source = 'a' x 40;
    my $older  = 'b' x 40;
    my $repo   = 'example/fixture';
    my $ref    = 'refs/heads/main';
    my %env = (
        PATH                  => $ENV{PATH},
        GITHUB_OUTPUT         => $output,
        GITHUB_EVENT_NAME     => 'workflow_dispatch',
        GITHUB_REPOSITORY     => $repo,
        GITHUB_REF            => $ref,
        GITHUB_WORKFLOW_REF   => "$repo/.github/workflows/build-linux.yml\@$ref",
        GITHUB_SHA            => $source,
        GITHUB_WORKFLOW_SHA   => $source,
        GITHUB_RUN_ATTEMPT    => '1',
        REQUESTED_ENTRY       => 'build-linux.yml',
        REVIEWED_ENTRY        => 'build-linux.yml',
        CANDIDATE_SHA         => $source,
        REVIEWED_SHA          => $source,
        REVIEWED_WORKFLOW_SHA => $source,
    );
    my %rebuild = (
        GITHUB_WORKFLOW_REF => "$repo/.github/workflows/build-windows.yml\@$ref",
        REQUESTED_ENTRY     => 'build-windows.yml',
        REVIEWED_ENTRY      => 'build-windows.yml',
        CANDIDATE_SHA       => $older,
        REVIEWED_SHA        => $older,
    );
    my @cases = (
        [ 'reviewed dispatch', {}, '1' ],
        [ 'reviewed Windows rebuild', { %rebuild, GITHUB_RUN_ATTEMPT => '2' }, '2' ],
        [ 'automatic event', { GITHUB_EVENT_NAME => 'push' } ],
        [ 'different caller ref', { GITHUB_REF => 'refs/heads/another' } ],
        [ 'unreviewed entry', { REVIEWED_ENTRY => 'another.yml' } ],
        [ 'missing approval', { REVIEWED_SHA => q{} } ],
        [ 'unreviewed candidate', { CANDIDATE_SHA => $older } ],
        [ 'different workflow', { GITHUB_WORKFLOW_SHA => $older } ],
        [ 'unreviewed workflow', { REVIEWED_WORKFLOW_SHA => $older } ],
        [ 'separate Linux source', { CANDIDATE_SHA => $older, REVIEWED_SHA => $older } ],
        [ 'Windows tag', { %rebuild, CANDIDATE_SHA => 'v1', REVIEWED_SHA => 'v1' } ],
        [ 'invalid attempt', { GITHUB_RUN_ATTEMPT => '0' } ],
    );
  SKIP: {
        skip 'supervisor fixture requires POSIX bash', 2 * scalar @cases
          if $^O eq 'MSWin32' || !executable_available('bash');
        for my $case (@cases) {
            my ( $label, $overrides, $attempt ) = @{$case};
            write_file( $output, q{} );
            local %ENV = ( %env, %{$overrides} );
            my ($code) = run_command( 'bash', '--noprofile', '--norc', $script );
            is( $code, defined $attempt ? 0 : 1, "supervisor status for $label" );
            is( read_fixture_file($output), defined $attempt ? "attempt=$attempt\n" : q{},
                "supervisor output for $label" );
        }
    }
    return;
}

sub supervisor_mutations {
    my ( $dir, $checker, $file, @cases ) = @_;
    my $path   = File::Spec->catfile( $dir, $file );
    my $source = read_fixture_file($path);
    for my $case (@cases) {
        my ( $before, $after, $label ) = @{$case};
        my $changed = $source;
        ok( $changed =~ s/\Q$before\E/$after/x, "mutate $label" );
        write_file( $path, $changed );
        my ( $code, $out ) = run_checker($checker);
        is( $code, 1, "reject $label" );
        like( $out, qr/\Q$file\E:[ ]supervisor/x,
            "identify supervisor violation for $label" );
    }
    write_file( $path, $source );
    return;
}

sub supervisor_fixtures {
    my ( $tmp, $checker ) = @_;
    my $dir = File::Spec->catdir( $tmp, '.github', 'workflows' );
    supervisor_mutations(
        $dir, $checker, 'reusable-supervisor.yml',
        [ 'environment: validation-supervisor', 'environment: other', 'wrong environment' ],
        [ 'vars.VALIDATION_SHA', 'github.sha', 'self-approved SHA' ],
        [ 'vars.VALIDATION_WORKFLOW ', 'inputs.entry ', 'self-approved caller' ],
        [ '== "$REVIEWED_WORKFLOW_SHA"', '!= "$REVIEWED_WORKFLOW_SHA"', 'unreviewed workflow' ],
        [ '== "$REVIEWED_SHA"', '!= "$REVIEWED_SHA"', 'inverted SHA guard' ],
        [ 'set -euo pipefail', 'set +e', 'ignored guard failure' ],
        [ '    steps:', "    steps:\n      - run: echo early", 'extra supervisor step' ],
        [ 'attempt: ${{ steps.approved.outputs.attempt }}', 'attempt: 2', 'forged attempt' ],
        [ '>> "$GITHUB_OUTPUT"', '> /dev/null', 'missing review output' ],
    );
    my @cases = (
        [ 'entry: build-linux.yml', 'entry: validation.yml', 'another entry' ],
        [ 'persist-credentials: false', "persist-credentials: false\n          ref: main",
            'moving branch instead of approved commit' ],
        [ 'persist-credentials: false', "persist-credentials: false\n          repository: example/other",
            'different source repository' ],
        [ '(inputs.linux_floor_toolchains)',
            '(always() && inputs.linux_floor_toolchains)', 'status override' ],
        [ '  interop:', "  unreviewed:\n    runs-on: ubuntu-latest\n"
              . "    steps:\n      - run: echo early\n  interop:", 'new unguarded job' ],
        [ '  interop:', "  'hidden': {}\n  interop:", 'quoted job key' ],
        [ '  interop:', "  interop:\n    steps: []\n  interop:", 'duplicate job' ],
        [ '  interop:', "jobs:\n  interop:", 'duplicate jobs block' ],
        [ 'outputs.attempt == github.run_attempt', 'outputs.attempt', 'stale approval' ],
        [ "github.run_attempt }}\n", "github.run_attempt }}\n      || true\n",
            'folded extension to the condition' ],
    );
    for my $job (qw(system-openssl-floor no-torrents install-components
        interop mixed-interop tunnel-proxy-interop snark-interop))
    {
        push @cases, [ "  $job:\n    needs: supervisor", "  $job:",
            "missing dependency in $job" ];
    }
    supervisor_mutations( $dir, $checker, 'build-linux.yml', @cases );
    supervisor_mutations(
        $dir, $checker, 'build-windows.yml',
        [ 'candidate: ${{ inputs.source_ref }}', 'candidate: ${{ github.sha }}',
            'unreviewed Windows rebuild' ],
        [ '[supervisor, windows-manual]', 'supervisor', 'missing manual prerequisite' ]
    );
    supervisor_mutations(
        $dir, $checker, 'build-android.yml',
        [ '[supervisor, android]', 'android', 'unreviewed Android signer' ],
        [ '&& (!cancelled()', '|| (!cancelled()', 'signer status override' ]
    );
    return;
}

sub linux_floor_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $linux =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'build-linux.yml' );
    my $floor_workflow_source = read_fixture_file($linux);
    my $ungated_floor         = $floor_workflow_source;
    ok(
        $ungated_floor =~ s/inputs\.linux_floor_toolchains/true/x,
        'fixture removes the distribution toolchain opt-in'
    );
    write_file( $linux, $ungated_floor );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires an explicit toolchain opt-in' );
    like(
        $out,
        qr/must[ ]stay[ ]gated[ ]on[ ]inputs\.linux_floor_toolchains/x,
        'diagnostic identifies the distribution toolchain gate'
    );
    for my $token (
        '-buildvcs=false', '-buildmode=pie', '-z,text',
        '--require-defined=C_RunPeerTest', './libi2pd_wrapper',
        'TestEmbeddedConfigurationAndDrain', 'TestDirectoryLeaseRefusal', 'length == 1',
        'floor-source.sha', 'floor-adapter-link.log', 'floor-adapter-test.jsonl' )
    {
        my $changed = $floor_workflow_source;
        ok( $changed =~ s/\Q$token\E//x, "remove $token from floor fixture" );
        write_file( $linux, $changed );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, "reject floor job without $token" );
        like( $out, qr/build-linux\.yml:[ ](?:missing[ ])?cgo/x,
            'diagnostic identifies the cgo contract' );
    }
    write_file( $linux, $floor_workflow_source );
    return;
}

sub android_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $android =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'build-android.yml' );
    my $android_source            = read_fixture_file($android);
    my $unbounded_instrumentation = $android_source;
    ok(
        $unbounded_instrumentation =~
          s/timeout[ ]--kill-after=15s[ ]30m[ ](?=\.\/gradlew)//x,
        'fixture removes the instrumentation command deadline'
    );
    write_file( $android, $unbounded_instrumentation );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects unbounded instrumentation' );
    like(
        $out,
        qr/Android[ ]instrumentation[ ]needs[ ]a[ ]deadline/x,
        'diagnostic identifies the instrumentation deadline'
    );
    write_file( $android, $android_source );
    my $kvm_access    = q{sudo chmod u+rw /dev/kvm};
    my $overbroad_kvm = $android_source;
    ok( $overbroad_kvm =~ s/\Q$kvm_access\E/sudo chmod a+rw \/dev\/kvm/x,
        'fixture widens the KVM device permissions' );
    write_file( $android, $overbroad_kvm );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects world-writable KVM setup' );
    like(
        $out,
        qr/Android[ ]UI[ ]must[ ]verify[ ]runner-only[ ]KVM[ ]access/x,
        'diagnostic identifies the KVM access boundary'
    );
    write_file( $android, $android_source );
    my $unbounded_adb = $android_source;
    my $adb_deadline  = 'timeout --kill-after=5s 15s ';
    my $adb_logcat    = q{"$ADB" -s emulator-5554 logcat};
    ok( $unbounded_adb =~ s/\Q$adb_deadline\E(\Q$adb_logcat\E)/$1/x,
        'fixture removes the logcat deadline' );
    write_file( $android, $unbounded_adb );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects unbounded emulator diagnostics' );
    like(
        $out,
        qr/Android[ ]emulator[ ]diagnostics[ ]must[ ]be[ ]bounded/x,
        'diagnostic identifies the missing ADB deadline'
    );
    write_file( $android, $android_source );
    my $unchecked_emulator = $android_source;
    my $liveness_check     = q{kill -0 "$emulator_pid"};
    ok(
        $unchecked_emulator =~ s/\Q$liveness_check\E/true/x,
        'fixture removes the emulator liveness check'
    );
    write_file( $android, $unchecked_emulator );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects unchecked emulator startup' );
    my $emulator_liveness =
      q{Android emulator startup must check process liveness};
    like( $out, qr/\Q$emulator_liveness\E/x,
        'diagnostic identifies the missing startup liveness check' );
    write_file( $android, $android_source );
    my $avd_listing   = q{"$emulator" -list-avds};
    my $unchecked_avd = $android_source;
    ok(
        $unchecked_avd =~ s/\Q$avd_listing\E/true/x,
        'fixture removes emulator-side AVD discovery'
    );
    write_file( $android, $unchecked_avd );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires emulator-side AVD discovery' );
    my $avd_lookup =
q{Android AVD producer and emulator must share a verified lookup directory};
    like( $out, qr/\Q$avd_lookup\E/x,
        'diagnostic identifies the shared AVD lookup directory' );
    write_file( $android, $android_source );
    my $package_guard  = q{name='dev[.]uhden[.]i2pd'};
    my @package_checks = $android_source =~ /\Q$package_guard\E/gx;
    is( scalar @package_checks,
        4, 'signer guards both APKs with exact package and version checks' );

    for my $mutated_check ( 1 .. 4 ) {
        my $candidate = $android_source;
        my $seen      = 0;
        $candidate =~ s/\Q$package_guard\E/
          ++$seen == $mutated_check ? q{name='dev.uhden.i2pd'} : $package_guard
        /gex;
        isnt( $candidate, $android_source, 'fixture widens one package match' );
        write_file( $android, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects wildcard package matching' );
        like(
            $out,
            qr/exact[ ]APK[ ](?:package|version)[ ]check[ ]missing/x,
            'diagnostic identifies the package check'
        );
    }
    write_file( $android, $android_source );
    my $api_floor_check  = q{grep -Fxq "minSdkVersion:'29'" <<<"$badging"};
    my @api_floor_checks = $android_source =~ /\Q$api_floor_check\E/gx;
    is(
        scalar @api_floor_checks,
        8,
'split, universal, instrumentation, unsigned and signer APKs guard the API 29 floor'
    );
    for my $mutated_check ( 7 .. 8 ) {
        my $candidate = $android_source;
        my $seen      = 0;
        $candidate =~ s/\Q$api_floor_check\E/
          ++$seen == $mutated_check
          ? q{grep -Fxq "minSdkVersion:'24'" <<<"$badging"}
          : $api_floor_check
        /gex;
        isnt( $candidate, $android_source,
            'fixture lowers one signer API-floor match' );
        write_file( $android, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects API-floor drift' );
        like(
            $out,
            qr/exact[ ]APK[ ]API[ ]floor[ ]check[ ]missing/x,
            'diagnostic identifies the signer API-floor check'
        );
    }
    for my $entry (
        [ 1, qr/APK[ ]verification[ ]must[ ]check[ ]API[ ]29[ ]floor/x ],
        [ 4, qr/\Qunsigned APK verification must check API 29 floor\E/x ]
      )
    {
        my ( $mutated_check, $diagnostic ) = @{$entry};
        my $candidate = $android_source;
        my $seen      = 0;
        $candidate =~ s/\Q$api_floor_check\E/
          ++$seen == $mutated_check
          ? q{true}
          : $api_floor_check
        /gex;
        isnt( $candidate, $android_source,
            'fixture removes one produced-APK API check' );
        write_file( $android, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'workflow checker rejects lost unsigned APK API-floor coverage' );
        like( $out, $diagnostic,
            'diagnostic identifies the produced-APK floor gap' );
    }
    write_file( $android, $android_source );
    my $unsafe_permissions = $android_source;
    $unsafe_permissions =~
s/[ ]{4}permissions:\n[ ]{6}actions:[ ]read[ ]{2}\#[^\n]+\n/    permissions: {}\n/x;
    isnt( $unsafe_permissions, $android_source,
        'fixture removes the signer actions read permission' );
    write_file( $android, $unsafe_permissions );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects an altered signer permission set' );
    like(
        $out,
        qr/signer[ ]must[ ]have[ ]only[ ]actions:[ ]read[ ]permission/x,
        'diagnostic identifies the signer permission contract'
    );
    write_file( $android, $android_source );
    my $missing_token = $android_source;
    ok(
        $missing_token =~
          s/^[ ]{10}github-token:[ ]\$\{\{[ ]github\.token[ ]\}\}\n//mx,
        'fixture removes the explicit artifact-download token'
    );
    write_file( $android, $missing_token );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires the cross-run download token' );
    like(
        $out,
        qr/signing[ ]boundary[ ]lacks[ ]github-token:/x,
        'diagnostic identifies the artifact-download token contract'
    );
    write_file( $android, $android_source );
    my $legacy_cert_label = $android_source;
    ok(
        $legacy_cert_label =~
s/\QV3.0 Signer: certificate SHA-256 digest:\E/Signer #1 certificate SHA-256 digest:/x,
        'fixture restores the legacy apksigner certificate label'
    );
    write_file( $android, $legacy_cert_label );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires the Build Tools 37 cert label' );
    like(
        $out,
        qr/signing[ ]boundary[ ]lacks[ ]V3\.0[ ]Signer:/x,
        'diagnostic identifies the certificate label contract'
    );
    write_file( $android, $android_source );

    # Mutate one occurrence at a time. Both jobs build x86_64, and
    # neither signer check may borrow its sibling's assertion.
    for my $guard (
        [
            '-DVCPKG_TARGET_TRIPLET=x64-android', 2,
            'Android dependency boundary'
        ],
        [ '-Pi2pd.abis=arm64-v8a,x86_64', 4, 'Android dependency boundary' ],
        [
            q{-Pi2pd.cmakeArgs="$I2PD_ANDROID_CMAKE_ARGS"}, 5,
            'Android dependency boundary'
        ],
        [
            q{<<<"$listing" | sort -u)" = arm64-v8a},
            2,
            'exact APK ABI check missing'
        ],
        [
            q{[[ "$INPUT_EXPECTED_COMMIT" == "$GITHUB_SHA" ]]},
            1, 'missing APK provenance'
        ],
        [
q{APK_ARTIFACT_ID: ${{ inputs.unsigned_artifact_id || needs.android.outputs.unsigned-apk-id }}},
            1,
            'missing APK provenance'
        ],
        [
            q{PRODUCER_RUN_ID: ${{ inputs.unsigned_run_id || github.run_id }}},
            1,
            'missing APK provenance'
        ],
        [ q{.repository.full_name == $repo},      1, 'missing APK provenance' ],
        [ q{.head_repository.full_name == $repo}, 1, 'missing APK provenance' ],
        [
            q{.path == ".github/workflows/build-android.yml"},
            1, 'missing APK provenance'
        ],
        [ q{.head_sha == $sha}, 2, 'missing APK provenance' ],
        [
            q{.name == "android-production-unsigned" and .expired == false},
            1, 'missing APK provenance'
        ],
        [
            q{(.workflow_run.id | tostring) == $run},
            1, 'missing APK provenance'
        ],
      )
    {
        my ( $operand, $count, $message ) = @{$guard};
        for my $which ( 1 .. $count ) {
            my $candidate = $android_source;
            my $seen      = 0;
            $candidate =~ s/\Q$operand\E/
              ++$seen == $which ? 'missing-boundary' : $operand
            /gex;
            is( $seen, $count, 'all expected Android boundaries are present' );
            isnt( $candidate, $android_source, 'one Android boundary changed' );
            write_file( $android, $candidate );
            ( $code, $out ) = run_checker($checker);
            is( $code, 1,
                'a correct sibling cannot authorize the missing boundary' );
            like( $out, qr/\Q$message\E/x,
                'diagnostic identifies the missing boundary' );
        }
    }
    write_file( $android, $android_source );
    for my $boundary (
        [
            '-DVCPKG_TARGET_TRIPLET=x64-android',
            '-DVCPKG_TARGET_TRIPLET=x86_64-android'
        ],
        [ '/vcpkg_installed/x64-android', '/vcpkg_installed/x86_64-android' ],
        [ '-DANDROID_ABI=x86_64',         '-DANDROID_ABI=x64' ],
        [ '-Pi2pd.abis=x86_64',           '-Pi2pd.abis=x64' ],
        [ '-DI2PD_ANDROID_X64_PREFIX=',   '-DI2PD_ANDROID_ARM64_PREFIX=' ],
        [ 'for abi in arm64-v8a x86_64;', 'for abi in arm64-v8a;' ],
        [ q{test "$architectures" = "$abi"}, 'true' ],
        [ 'accepted_lint_ids=()', 'accepted_lint_ids=(InconsistentLayout)' ],
        [
            'Unexpected Android Lint warning ID(s)',
            'Unexpected Android Lint warning'
        ],
        [ q{verify_apk_zip_and_dex "$apk" "$variant $abi"},   'true' ],
        [ q{verify_apk_zip_and_dex "$apk" "universal"},       'true' ],
        [ q{verify_apk_zip_and_dex "$apk" "instrumentation"}, 'true' ],
        [
            q{-DVCPKG_OVERLAY_TRIPLETS="$GITHUB_WORKSPACE/contrib/ci/android"},
            '-DVCPKG_OVERLAY_TRIPLETS=missing'
        ],
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $android_source;
        ok( $candidate =~ s/\Q$before\E/$after/gx,
            'Android fixture changes a real dependency boundary' );
        write_file( $android, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects ABI/triplet drift' );
        like(
            $out,
            qr/Android[ ]dependency[ ]boundary/x,
            'Android diagnostic identifies the dependency contract'
        );
    }
    write_file( $android, $android_source );
    for my $boundary (
        [ 'writeJava25R8Classpath', 'missingR8ReportTask' ],
        [
            'R8_JAR=$(cat android/build/reports/java25/r8-classpath.txt)',
            'R8_JAR=$(find "$HOME/.gradle" -name "r8*.jar" -print -quit)'
        ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $android_source;
        ok( $candidate =~ s/\Q$before\E/$after/x,
            'R8 fixture changes the actual probe dependency' );
        write_file( $android, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'probe refuses arbitrary cached R8 selection' );
        like(
            $out,
            qr/Java[ ]25[ ]probe/x,
            'R8 resolution boundary is diagnosed'
        );
    }
    write_file( $android, $android_source );
    my $missing_main = $android_source;
    ok(
        $missing_main =~ s/^[ ]{2}android:/  android-renamed:/mx,
        'negative fixture renames the required main Android job'
    );
    write_file( $android, $missing_main );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects missing main Android coverage' );
    like(
        $out,
        qr/missing[ ]Android[ ]dependency[ ]job[ ]'android'/x,
        'missing job diagnostic identifies the dependency contract'
    );
    write_file( $android, $android_source );
    my $overlay = File::Spec->catfile( $tmp, 'contrib', 'ci', 'android',
        'x64-android.cmake' );
    my $overlay_source = read_fixture_file($overlay);
    my $wrong_floor    = $overlay_source;
    my $floor_before   = 'VCPKG_CMAKE_SYSTEM_VERSION 29';
    my $floor_after    = 'VCPKG_CMAKE_SYSTEM_VERSION 28';
    ok(
        $wrong_floor =~ s/\Q$floor_before\E/$floor_after/x,
        'Android fixture lowers the real dependency API floor'
    );
    write_file( $overlay, $wrong_floor );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects dependency API drift' );
    like(
        $out,
        qr/Android[ ]dependency[ ]boundary/x,
        'API floor diagnostic identifies the overlay contract'
    );
    write_file( $overlay, $overlay_source );
    return;
}

sub stage_candidate_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $action = File::Spec->catfile( $tmp, '.github', 'actions',
        'stage-candidate', 'action.yml' );
    my $action_source = read_fixture_file($action);
    my $tar_archive   = $action_source;
    ok(
        $tar_archive =~ s/archive="\$name[.]zip"/archive="\$name.tar.gz"/x,
        'fixture downgrades Windows candidate archive to tar.gz'
    );
    write_file( $action, $tar_archive );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects a tar.gz Windows candidate' );
    like(
        $out,
        qr/pinned[ ]ZIP[ ]contract[ ]lacks/x,
        'diagnostic identifies the ZIP staging contract'
    );
    for my $check (
        q{test "$GITHUB_REF" = refs/heads/main},
        q{test "$GITHUB_WORKFLOW_SHA" = "$GITHUB_SHA"},
        q{test "$RUNNER_OS" = Windows},
        q{[[ "$source_commit" == "$SOURCE_REF" ]]},
        q{test "$(git rev-parse HEAD)" = "$source_commit"}
      )
    {
        my $changed = $action_source;
        ok( $changed =~ s/\Q$check\E/true/x, 'remove a staging revision check' );
        write_file( $action, $changed );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'candidate bundling rejects missing revision checks' );
        like( $out, qr/changed[ ]source[ ]revision[ ]guard/x,
            'the staging guard identifies the missing check' );
    }
    write_file( $action, $action_source );
    my $windows =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'build-windows.yml' );
    my $windows_source = read_fixture_file($windows);
    my $missing_stage  = $windows_source;
    ok(
        $missing_stage =~
          s/path:[ ][.]workflow-stage/path: .workflow-stage-missing/x,
        'fixture removes the current staging action checkout path'
    );
    write_file( $windows, $missing_stage );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires pinned rebuild staging action' );
    like(
        $out,
        qr/pinned[ ]rebuild[ ]contract[ ]lacks[ ]path:/x,
        'diagnostic identifies the staging action checkout path'
    );
    my $head = q{test "$(git rev-parse --verify HEAD)" = "$EXPECTED_SHA"};
    my @jobs = qw(windows-manual build build-msvc);
    for my $job (@jobs) {
        my $changed = $windows_source;
        my $index = 0;
        $changed =~ s/\Q$head\E/$jobs[$index++] eq $job ? 'true' : $head/gex;
        isnt( $changed, $windows_source, "remove the $job checkout check" );
        write_file( $windows, $changed );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, "reject unverified checkout in $job" );
        my $expected = "unverified source checkout in $job";
        like( $out, qr/\Q$expected\E/x, 'another job cannot supply the check' );
    }
    for my $check (
        q{artifact: ${{ steps.upload.outputs.artifact-id }}},
        q{digest: ${{ steps.manual.outputs.sha256 }}},
        q{[[ "$MANUAL_ATTEMPT" == "$GITHUB_RUN_ATTEMPT" ]]},
        q{[[ "$MANUAL_ID" =~ ^[1-9][0-9]*$ ]]},
        q{artifact-ids: ${{ needs.windows-manual.outputs.artifact }}},
        q{merge-multiple: true},
        q{digest-mismatch: error},
        q{printf '%s  openi2pd.chm\n' "$MANUAL_SHA256" | sha256sum -c -}
      )
    {
        my $changed = $windows_source;
        ok( $changed =~ s/\Q$check\E/# $check/x, 'comment out one manual check' );
        write_file( $windows, $changed );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'staging requires the approved compiled manual' );
        like( $out, qr/missing[ ]manual[ ](?:producer|artifact)/x,
            'the checker identifies the affected manual boundary' );
    }
    my $legacy = $windows_source;
    my $build = 'cmake --build build-msvc --config Release --parallel 2';
    ok( $legacy =~ s/\Q$build\E\n/$build --target test-torrent-grant\n/x,
        'require a current-only MSVC target in a historical rebuild' );
    write_file( $windows, $legacy );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'historical source builds its own MSVC target graph' );
    like( $out, qr/missing[ ]MSVC[ ]rebuild/x,
        'the checker identifies the MSVC rebuild branch' );
    my $unverified = $windows_source;
    my $verify = q{test "$(git -C .workflow-stage rev-parse --verify HEAD)" = "$GITHUB_SHA"};
    ok( $unverified =~ s/\Q$verify\E/# $verify/x,
        'comment out verification of the workflow checkout' );
    write_file( $windows, $unverified );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'reject a commented staging verification' );
    like( $out, qr/pinned[ ]rebuild[ ]contract[ ]lacks[ ]test/x,
        'the checker requires an active check of the bundler commit' );
    my $early = $windows_source;
    my $stage = 'Load current staging action for pinned rebuild';
    my $install = 'Stage Windows install tree';
    ok( $early =~ s/\Q$stage\E/$install/x, 'move the installation marker' );
    ok( $early =~ s/\Q$install\E/$stage/x, 'move the staging checkout marker' );
    write_file( $windows, $early );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'pinned staging cannot alter the tested source before install' );
    like( $out, qr/missing[ ]or[ ]misplaced[ ]step/x,
        'staging order is part of the checkout contract' );
    write_file( $windows, $windows_source );
    return;
}

sub windows_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $windows =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'build-windows.yml' );
    open my $fh, '<', $windows or BAIL_OUT("read workflow fixture: $!");
    my $source = do { local $/ = undef; <$fh> };
    close $fh or BAIL_OUT("close workflow fixture: $!");
    my $crash_debugger        = qr/ crash [ ] debugger [ ] line /x;
    my $crash_file            = qr/ crash [ ] command [ ] file /x;
    my $worker_initialization = 'worker initialization diagnostic';
    my $worker_diagnostic     = qr/
        \Q$worker_initialization\E
        | unsupported [ ] $crash_debugger
        | missing [ ] bounded [ ] $crash_file
    /x;
    my $reusable = $source;
    $reusable =~ s/^([ ]{2}workflow_dispatch:)/  workflow_call:\n$1/mx;
    isnt( $reusable, $source, 'workflow fixture adds a reusable trigger' );
    write_file( $windows, $reusable );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects reusable workflow triggers' );
    like(
        $out,
        qr/unsupported[ ]trigger[ ]'workflow_call'/x,
        'reusable trigger reports its unsupported event'
    );
    write_file( $windows, $source );

    my $unarmed = $source;
    ok(
        $unarmed =~ s/^ [ ]* \.echo[ ]OPENI2PD_HEAP_ARMED \n //mx,
        'fixture removes the executed PageHeap marker'
    );
    write_file( $windows, $unarmed );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects unarmed PageHeap diagnostics' );
    like(
        $out,
        qr/heap[ ]diagnostics[ ]must[ ]arm/x,
        'diagnostic identifies missing PageHeap arming'
    );
    write_file( $windows, $source );

    for my $marker (qw(OPENI2PD_HEAP_ARMED OPENI2PD_PROBE_ARMED)) {
        my $early_resume = $source;
        ok(
            $early_resume =~
              s/^([ ]*)\.echo[ ]\Q$marker\E$/$1g\n$1.echo $marker/mx,
            "insert premature resume before $marker"
        );
        write_file( $windows, $early_resume );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, "reject premature resume before $marker" );
        like(
            $out,
            qr/debugger[ ]requires[ ]one[ ]final[ ]resume/x,
            'identify the misplaced debugger resume'
        );
    }
    write_file( $windows, $source );

    for my $unsafe ( 'kp 40', '.dump /ma unsafe.dmp', 'dv' ) {
        my $candidate = $source;
        $candidate =~ s/kc[ ]40/$unsafe/gx;
        write_file( $windows, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'workflow checker rejects memory or argument collection' );
        like(
            $out,
            qr/code[ ]locations[ ]only/x,
            'crash evidence privacy diagnostic'
        );
    }
    write_file( $windows, $source );
    my $invalid_quit = $source;
    $invalid_quit =~ s/;[ ]q"/; q 1"/gx;
    isnt( $invalid_quit, $source,
        'debugger fixture adds an invalid quit operand' );
    write_file( $windows, $invalid_quit );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'debugger quit must not use an unsupported exit operand' );
    like(
        $out,
        qr/code[ ]locations[ ]only/x,
        'invalid quit fails command allowlist'
    );
    my $no_marker = $source;
    $no_marker =~ s/debugger[ ]exception/debugger ignored/x;
    write_file( $windows, $no_marker );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'debugger zero exit cannot hide an exception marker' );
    like(
        $out,
        qr/crash[ ]marker[ ]must[ ]fail/x,
        'marker classification is required'
    );
    write_file( $windows, $source );

    for my $boundary (
        [ q{$debugArguments = @('-G', }, q{$debugArguments = @('-G', '-o', } ],
        [
            q{$debugArguments = @('-G', '-noshell', },
            q{$debugArguments = @('-G', }
        ],
        [ qr{,\s*'test-privsep-windows-supervisor'(?=\s*\)\))}x, '' ],
        [ '0xc0000142',                                          '0xc0000143' ],
        [ q{$debugger.WaitForExit(120000)}, q{$debugger.WaitForExit()} ],
        [
            'build-msvc/tests/Release/test-privsep-windows-supervisor.exe',
            'missing-image.exe'
        ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $source;

        # Only the final worker-list operand permits layout whitespace.
        # Other mutations keep their exact literal authority boundaries.
        my $pattern = ref($before) eq 'Regexp' ? $before : qr/\Q$before\E/x;
        ok( $candidate =~ s/(.*)$pattern/$1$after/sx,
            'worker diagnostic mutation changes its final worker boundary' );
        write_file( $windows, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
'worker diagnostic requires parent-only tracing and bounded evidence'
        );
        like( $out, $worker_diagnostic,
            'worker diagnostic names its missing evidence boundary' );
    }
    write_file( $windows, $source );
    for my $boundary (
        [ '--diagnose-worker-initialization', '--privsep-worker' ],
        [
            q{$flagProcess.WaitForExit((Remaining-ProbeMilliseconds))},
            q{$flagProcess.WaitForExit()}
        ],
        [
            q{$debugger.WaitForExit((Remaining-ProbeMilliseconds))},
            q{$debugger.WaitForExit()}
        ],
        [ q{$process.WaitForExit(5000)}, q{$process.WaitForExit()} ],
        [
            q{$flagProcess.WaitForExit((Remaining-ProbeMilliseconds))},
            q{$debugger.WaitForExit((Remaining-ProbeMilliseconds))}
        ],
        [
            q!function Remaining-ProbeMilliseconds {!,
            q!$unreviewed.WaitForExit(); function Remaining-ProbeMilliseconds {!
        ],
        [ '60000 - $probeClock.ElapsedMilliseconds', '60000' ],
        [ q{@('/i', $image, '+sls')}, q{@('/i', $image, '-sls')} ],
        [
            q{$savedKind = $key.GetValueKind('GlobalFlag')},
            q{$savedKind = $null}
        ],
        [
            q{$restoreKey.SetValue('GlobalFlag', $savedFlag, $savedKind)},
            q{$restoreKey.SetValue('GlobalFlag', 0)}
        ],
        [
            q{$restoreKey.DeleteValue('GlobalFlag', $false)},
            q{$restoreKey.DeleteValue('OtherFlag', $false)}
        ],
        [ 'startup probe: exit=0', 'startup probe: ignored=0' ],
        [
            'contained startup probe child exited',
            'startup probe debugger failed'
        ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/x,
            'startup probe mutation changes its closed boundary' );
        write_file( $windows, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'child tracing requires the bounded nonsecret probe' );
        like(
            $out,
            qr/startup[ ]probe/x,
            'probe privacy boundary is diagnosed'
        );
    }
    write_file( $windows, $source );
    for my $boundary (
        [ '@edx == 0xc0000142',         '@edx == 0' ],
        [ '.echo OPENI2PD_PROBE_ARMED', '.echo UNARMED' ],
        [ 'sxn ibp',                    'sxe ibp' ],
        [ 'sxn ibp',                    'sxn 0x80000003' ],
        [
            ".echo OPENI2PD_PROBE_ARMED\n          sxn ibp",
            "sxn ibp\n          .echo OPENI2PD_PROBE_ARMED"
        ],
        [ 'lmvm ntdll', 'lmvm kernel32' ],
        [
'OPENI2PD_PROBE_KERNELBASE; .reload /f kernelbase.dll; lmvm kernelbase; g',
'OPENI2PD_PROBE_KERNELBASE; .reload /f kernelbase.dll; lmvm kernel32; g'
        ],
        [ 'ld:kernelbase.dll',         'ld:kernel32.dll' ],
        [ '.reload /f kernelbase.dll', '.reload kernelbase.dll' ],
        [ '.reload /f kernelbase.dll', '.reload /f /i kernelbase.dll' ],
        [
            'https://msdl.microsoft.com/download/symbols',
            'https://invalid.example/symbols'
        ],
        [
            q{$probeArguments = @('-o'},
            q{$probeArguments = @('-g', '-G', '-o'}
        ],
        [
            'OPENI2PD_PROBE_TERMINATION; ln @rip; ln @$ra; ub @$ra L20; kc 40',
            'OPENI2PD_PROBE_TERMINATION; ln @rip; kp 40'
        ],
        [ 'NtTerminateProcess', 'ExitProcess' ],
        [ 'ub @$ra L20; ',      '' ],
        [
            'OPENI2PD_PROBE_EXIT; .lastevent',
            'OPENI2PD_PROBE_EXIT; .lastevent; g'
        ],
        [
            q{sxn -c ".echo OPENI2PD_PROBE_EXIT; .lastevent" epr},
            q{sxe -c ".echo OPENI2PD_PROBE_EXIT; .lastevent" epr}
        ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/x,
            'probe termination mutation changes its evidence boundary' );
        write_file( $windows, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'probe termination capture requires its exact safe grammar' );
        like(
            $out,
            qr/startup[ ]probe/x,
            'termination evidence gap is diagnosed'
        );
    }
    write_file( $windows, $source );
    for my $boundary (
        [ 'k 20',                                    'kp 20' ],
        [ 'k 20',                                    'kc 20' ],
        [ q{? @$ra; },                               '' ],
        [ 'OPENI2PD_MODAL; ? @$ra; k 20',            'OPENI2PD_MODAL; dv' ],
        [ 'WaitForExit(20000)',                      'WaitForExit()' ],
        [ q{@('-G', '-noshell', '-logo'},            q{@('-G', '-o', '-logo'} ],
        [
            join( "\n",
                q{- name: Run CTest},
                q{        if: ${{ always() && steps.msys2_build.outcome == 'success' }}}
            ),
            join( "\n", q{- name: Run CTest}, q{        if: false} )
        ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/x,
            'startup diagnostic mutation changes a real boundary' );
        write_file( $windows, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'startup diagnostics retain privacy, bounds and CTest' );
        like(
            $out,
            qr/startup[ ]diagnostics|startup[ ]diagnostic[ ]contract/x,
            'startup diagnostic identifies its unsafe boundary'
        );
    }
    write_file( $windows, $source );
    return;
}

sub port_report_fixtures {
    my ($tmp) = @_;
    my $reader = File::Spec->catfile(
        $root, 'tests', 'interop', 'check-ctest-verdicts.pl'
    );
    my $path = File::Spec->catfile( $tmp, 'native-ctest.xml' );
    my $good = '<testcase name="test-unix-peer" status="run">'
      . '<system-out>synthetic-path</system-out></testcase>';
    for my $fixture (
        [ $good, 0 ],
        [ $good . $good, 1 ],
        [ $good . '<testcase name="test-unrequested" status="run"/>', 1 ],
        [ $good . '<testcase name="test-unrequested"', 1 ],
        [ $good . '<testcase status="run"/>', 1 ],
        [ '<testcase name="test-unix-peer" status="run" status="fail"/>', 1 ],
        [ '<testcase name="test-unix-peer" status="run" disabled="true"/>', 1 ],
        [ '<testcase name="test-unix-peer" status="run"><error/></testcase>', 1 ],
        [ '<testcase name="test-unix-peer" status="fail"/>', 1 ],
        [ '<testcase name="test-unix-peer" status="notrun"/>', 1 ],
        [ '<testcase name="test-unix-peer" status="run"><skipped/></testcase>', 1 ],
        [ '<testcase name="test-unix-peer" status="run"><failure>synthetic-path</failure></testcase>', 1 ],
        [ '<testcase name="test-unix-peer"/>', 1 ],
        [ q{}, 1 ]
      )
    {
        my ( $input, $expected ) = @{$fixture};
        write_file( $path, "<testsuite>$input</testsuite>\n" );
        my ( $code, $out ) =
          run_checker( $reader, '--summary-junit', $path, 'test-unix-peer' );
        is( $code, $expected, 'a visible verdict requires one complete passing case' );
        like( $out, qr/<testcase[ ]name="test-unix-peer"[ ]status=/x,
            'retain the required test name and run status' );
        is( index( $out, '<failure ' ) >= 0 ? 1 : 0, $expected,
            'the public summary preserves failure' );
        unlike( $out, qr/synthetic-path|test-unrequested|system-out/x,
            'no unsolicited names, output or diagnostics in the public report' );
    }
    for my $invalid (
        "<testsuite>$good",
        qq{<testsuite failures="1">$good</testsuite>},
        qq{<testsuite tests="1" tests="1">$good</testsuite>},
        qq{<testsuite tests="invalid">$good</testsuite>},
        qq{<testsuite tests="2">$good</testsuite>}
      )
    {
        write_file( $path, $invalid );
        my ($code) = run_checker( $reader, '--summary-junit', $path, 'test-unix-peer' );
        is( $code, 1, 'reject incomplete or inconsistent suite metadata' );
    }

    # The Linux Java comparison also consumes this reader. Keep its
    # mixed-case names and optional status on older reports.
    my $interop = '<testcase name="interop-reference"/>'
      . '<testcase name="interop-su3-P256" status="run"/>';
    for my $duplicate ( 0, 1 ) {
        my $body = $interop x ( 1 + $duplicate );
        write_file( $path, "<testsuite>$body</testsuite>" );
        my ($code) = run_checker( $reader, $path, 'interop-reference', 'interop-su3-P256' );
        is( $code, $duplicate, 'the Linux reader still requires each named case exactly once' );
    }
    unix_inventory_fixtures( $reader, $path );
    return;
}

sub unix_inventory_fixtures {
    my ( $reader, $path ) = @_;
    my @common = qw(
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
    for my $os (qw(FreeBSD NetBSD Darwin)) {
        my @expected = @common;
        push @expected, 'test-freebsd-capsicum' if $os eq 'FreeBSD';
        my ( $code, $list ) = run_checker( $reader, '--unix-tests', $os );
        is( $code, 0, "read the $os test list" );
        is_deeply( [ split /\r?\n/x, $list ], \@expected, "$os requires its own test set" );
        my $suite = qq{<?xml version="1.0" encoding="UTF-8"?>\n<testsuite name="fixture"\n}
          . q{ tests="} . scalar(@expected) . qq{" failures="0" skipped="0">\n};
        for my $name (@expected) {
            $suite .= qq{  <testcase name="$name" classname="$name" time="0.1" status="run">\n}
              . qq{    <properties/><system-out>synthetic-path</system-out>\n  </testcase>\n};
        }
        write_file( $path, "$suite</testsuite>\n" );
        my @args = ( '--summary-junit', $path, '--unix-tests', $os );
        my ( $guest, $public ) = run_checker( $reader, @args );
        is( $guest, 0, "$os accepts the complete CTest suite" );
        unlike( $public, qr/synthetic-path|system-out|classname/x, 'drop all captured metadata' );
        write_file( $path, $public );
        my ( $host, $filtered ) = run_checker( $reader, @args );
        is( $host, 0, 'the host accepts its own guest inventory' );
        is( $filtered, $public, 'reconstruct the same summary on the host' );
        my $other = $os eq 'FreeBSD' ? 'NetBSD' : 'FreeBSD';
        my ($mismatch) =
          run_checker( $reader, '--summary-junit', $path, '--unix-tests', $other );
        is( $mismatch, 1, 'a different Capsicum selection fails the host check' );
    }
    my ($unknown) = run_checker( $reader, '--unix-tests', 'unknown' );
    isnt( $unknown, 0, 'an unknown system has no default test selection' );
    return;
}

sub unix_port_fixtures {
    my ( $tmp, $checker ) = @_;
    my $workflow = '.github/workflows/build-unix-ports.yml';
    my $action   = '.github/actions/report-unix-port/action.yml';
    my $driver   = 'contrib/ci/unix-port-test.sh';
    for my $row (
        [ $workflow, 'shell: freebsd {0}', 'shell: bash' ],
        [ $workflow, 'shell: netbsd {0}', 'shell: bash' ],
        [ $workflow, 'copyback: true',     'copyback: false' ],
        [ $workflow, 'macos-26-intel',     'macos-26' ],
        [ $workflow, 'su -l openport -c',  'sh -c' ],
        [ $workflow, 'perl5 git pkgconf',  'perl5 pkgconf' ],
        [ $workflow, 'perl git-base pkgconf', 'perl pkgconf' ],
        [ $workflow, 'exit "$status"', 'exit 0' ],
        [ $workflow, 'if: always()', 'if: success()' ],
        [ $workflow, 'tar --exclude=./.git -cf "$archive" .', 'tar -cf "$archive" ./*' ],
        [ $driver, '--unix-tests "$system"', '--unix-tests Darwin' ],
        [ $driver, 'id -u', 'id -g' ],
        [ $driver, 'ctest --help', 'ctest --version' ],
        [ $driver, 'share/man/man1/$program.1', 'bin/$program' ],
        [ $driver, '--tests-from-file', '--exclude-from-file' ],
        [ $driver, 'ctest --test-dir', 'ctest --output-on-failure --test-dir' ],
        [ $driver, 'unset CTEST_OUTPUT_ON_FAILURE', 'export CTEST_OUTPUT_ON_FAILURE=1' ],
        [ $driver, '--no-tests=error', '--no-tests=ignore' ],
        [ $driver, 'exit "$test_result"', 'exit 0' ],
        [ $driver, 'exit "$verdict_result"', 'exit 0' ],
        [ $driver, '--summary-junit', q{} ],
        [ $action, 'port-reports/ctest.xml', 'port-reports/**' ],
        [ $action, 'report=port-reports', 'report=port-results' ],
        [ $action, 'success|failure|cancelled)', '*)' ],
        [ $action, '${BASH_REMATCH[1]} == "$system"', 'true' ],
        [ $action, '-le 8192', '-le 16384' ],
        [ $action, '--summary-junit', q{} ],
        [ $action, '"$JOB_RESULT" == success', '"$JOB_RESULT" == failure' ],
        [ $action, '"$verdict_result" == 0', 'true' ],
        [ $action, 'retention-days: 7', 'retention-days: 90' ]
      )
    {
        my ( $name, $from, $to ) = @{$row};
        my $file = File::Spec->catfile( $tmp, split m{/}x, $name );
        my $source = read_fixture_file($file);
        my $candidate = $source;
        ok( $candidate =~ s/\Q$from\E/$to/gx, 'mutate a Unix port boundary' );
        write_file( $file, $candidate );
        my ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'reject a weakened port job' );
        like( $out, qr/Unix[ ]port[ ]evidence/x, 'report the port evidence contract' );
        write_file( $file, $source );
    }
    my $file = File::Spec->catfile( $tmp, split m{/}x, $workflow );
    my $content = read_fixture_file($file);
    unlink $file or BAIL_OUT('remove the temporary Unix workflow');
    my ( $missing, $message ) = run_checker($checker);
    is( $missing, 1, 'the complete Unix campaign cannot disappear' );
    like( $message, qr/build-unix-ports[.]yml:[ ]missing[ ]required/x,
        'identify the missing Unix workflow' );
    write_file( $file, $content );
    port_report_fixtures($tmp);
    return;
}

sub openbsd_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $openbsd =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'build-openbsd.yml' );
    my $openbsd_source = read_fixture_file($openbsd);
    for my $boundary (
        [ 'copyback: true',             'copyback: false' ],
        [ 'sync: rsync',                'sync: no' ],
        [ 'custom-shell-name: openbsd', 'custom-shell-name: other' ],
        [ 'shell: openbsd {0}',         'shell: bash' ],
        [ 'exit "$build_status"',       'exit 0' ],
        [ 'if: always()',               'if: success()' ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $openbsd_source;
        my $changed   = $candidate =~ s/\Q$before\E/$after/x;
        ok( $changed, 'OpenBSD mutation changes an actual copyback boundary' );
        write_file( $openbsd, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'OpenBSD command failure must retain host evidence' );
        like(
            $out,
            qr/OpenBSD[ ]failure[ ]copyback/x,
            'OpenBSD diagnostic identifies the lost copyback contract'
        );
    }
    my $without_make_strict = $openbsd_source;
    my $make_strict_removed = $without_make_strict =~
      s/(CMAKE_FLAGS="[^"\n]+)[ ]-DI2PD_WARNINGS_AS_ERRORS=[^"\n]+"/$1"/mx;
    ok( $make_strict_removed,
        'remove strict warnings from the Make invocation only' );
    write_file( $openbsd, $without_make_strict );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'the primary build cannot cover a missing Make strict flag' );
    like(
        $out,
        qr/POSIX[ ]Make[ ]front[ ]end[ ]\/[ ]-DI2PD_WARNINGS_AS_ERRORS/x,
        'strict warning diagnostic identifies the secondary build'
    );

    my $without_upload = $openbsd_source;
    my $removed_upload = $without_upload =~ s/^[ \t]*build[.]log[ \t]*\n//mx;
    ok( $removed_upload, 'OpenBSD mutation removes upload entry only' );
    write_file( $openbsd, $without_upload );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'OpenBSD build capture alone cannot satisfy artifact upload' );
    my $openbsd_upload = q{OpenBSD failure copyback missing: upload build.log};
    like( $out, qr/\Q$openbsd_upload\E/x,
        'OpenBSD upload diagnostic is independent of command capture' );

    for my $entry (
        [ 'Run OpenBSD test suite',                 'build_openbsd' ],
        [ 'Run OpenBSD non-root credential checks', 'provision_credentials' ],
        [
            'Run OpenBSD privileged credential drop check',
            'provision_credentials'
        ],
        [ 'Build with the OpenBSD POSIX Make front end', 'build_openbsd' ]
      )
    {
        my ( $name, $dependency ) = @{$entry};
        my $candidate = $openbsd_source;
        my $header    = "      - name: $name\n";
        my $gate =
            $header
          . '        if: ${{ !cancelled() && steps.'
          . $dependency
          . ".outcome == 'success' }}\n";
        my $changed = $candidate =~ s/\Q$gate\E/$header/x;
        ok( $changed, 'OpenBSD mutation removes one independent phase gate' );
        write_file( $openbsd, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'OpenBSD phase must survive a sibling failure' );
        like(
            $out,
            qr/OpenBSD[ ]failure[ ]copyback[ ]missing:[ ]\Q$name\E/x,
            'OpenBSD phase diagnostic identifies the missing gate'
        );
    }
    my $action_run = $openbsd_source;
    my $added_run  = $action_run =~ s{([ ]{12}pkg_add[ ][^\n]+\n)}
      {$1 . "          run: |\n            exit 0\n"}ex;
    ok( $added_run, 'OpenBSD mutation inserts an action run input' );
    write_file( $openbsd, $action_run );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'OpenBSD build must use the failure-preserving custom shell' );
    my $openbsd_run = q{OpenBSD failure copyback forbids the action run input};
    like( $out, qr/\Q$openbsd_run\E/x,
        'OpenBSD action run diagnostic retains the known failure cause' );

    for my $boundary (
        [
            q{envs: 'STRICT_WARNINGS'},
            q{envs: ''},
            q{OpenBSD failure copyback missing: prepare envs: 'STRICT_WARNINGS'}
        ],
        [
            q{-DI2PD_WARNINGS_AS_ERRORS="$STRICT_WARNINGS"},
            q{-DI2PD_WARNINGS_AS_ERRORS=OFF},
            q{OpenBSD failure copyback missing: build -DI2PD_WARNINGS_AS_ERRORS}
        ],
        [
            q{-DI2PD_WARNINGS_AS_ERRORS="$STRICT_WARNINGS"},
q{-DI2PD_WARNINGS_AS_ERRORS=${{ inputs.warnings_as_errors && 'ON' || 'OFF' }}},
            q{OpenBSD build must not interpolate inputs directly in run}
        ]
      )
    {
        my ( $before, $after, $diagnostic ) = @{$boundary};
        my $candidate = $openbsd_source;
        ok( $candidate =~ s/\Q$before\E/$after/x,
            'OpenBSD strict-warning mutation changes the bound input' );
        write_file( $openbsd, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'OpenBSD strict-warning input retains env and validation bounds' );
        like( $out, qr/\Q$diagnostic\E/x, 'OpenBSD strict-warning diagnostic' );
    }
    write_file( $openbsd, $openbsd_source );
    return;
}

sub crypto_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $crypto =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'crypto-tsan.yml' );
    my $crypto_source = read_fixture_file($crypto);
    my $crypto_action = File::Spec->catfile( $tmp, '.github', 'actions',
        'tsan-openssl', 'action.yml' );
    my $crypto_action_source = read_fixture_file($crypto_action);

    for my $boundary (
        [ '-fsanitize=thread',                        '-fsanitize=address' ],
        [ 'git apply --check "$patch_file"',          'true' ],
        [ 'e6d19b7ea82019f3b12f1dc6c291e4d7bda36e39', 'unpinned' ],
        [ '-DWITH_THREADSANITIZER=ON', '-DWITH_THREADSANITIZER=OFF' ],
        [
            '-DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread -Wl,--build-id=sha1"',
            '-DCMAKE_EXE_LINKER_FLAGS="-Wl,--build-id=sha1"'
        ],
        [ '--target test-clientcontext-registry', '--target i2pd' ],
        [
            'ctest --test-dir "$diagnostic/project" -j 1',
            'ctest --test-dir "$diagnostic/project" -j 2'
        ],
        [
            'staged="$GITHUB_WORKSPACE/crypto-tsan-evidence"',
            'staged="$RUNNER_TEMP/evidence"'
        ],
        [ 'path: crypto-tsan-evidence', 'path: elsewhere' ],
        [ 'readelf -n "$image"',        'true' ],
        [ 'if-no-files-found: error',   'if-no-files-found: warn' ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        write_file( $crypto,        $crypto_source );
        write_file( $crypto_action, $crypto_action_source );
        my $target =
          index( $crypto_source, $before ) >= 0 ? $crypto : $crypto_action;
        my $candidate =
          $target eq $crypto ? $crypto_source : $crypto_action_source;
        my $changed = $candidate =~ s/\Q$before\E/$after/x;
        ok( $changed, 'crypto diagnostic mutation changes a real boundary' );
        write_file( $target, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'crypto diagnostic requires pinned complete instrumentation' );
        like(
            $out,
            qr/missing[ ]instrumented[ ]crypto[ ]boundary/x,
            'crypto diagnostic reports its missing contract'
        );
    }
    write_file( $crypto_action, $crypto_action_source );
    my $suppressed = $crypto_source;
    $suppressed =~ s/halt_on_error=1/halt_on_error=0/x;
    write_file( $crypto, $suppressed );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'crypto diagnostic cannot silence sanitizer failures' );
    like(
        $out,
        qr/sanitizer[ ]suppressions[ ]are[ ]forbidden/x,
        'crypto diagnostic keeps sanitizer findings actionable'
    );
    write_file( $crypto, $crypto_source );
    my $macro_patch = File::Spec->catfile( $tmp, '.github', 'patches',
        'openssl-tsan-compiler-macro.patch' );
    my $macro_source = read_fixture_file($macro_patch);

    for my $required (
        '+#if !defined(__SANITIZE_THREAD__)',
        ' #include <sanitizer/tsan_interface.h>',
        'f99bbcd5afff69840f2bfed92458cd5ac092cf91'
      )
    {
        my $incomplete = $macro_source;
        my $changed    = $incomplete =~ s/\Q$required\E/missing-context/x;
        ok( $changed, 'macro patch mutation changes actual context' );
        write_file( $macro_patch, $incomplete );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'OpenSSL adaptation requires guard, context and provenance' );
        like(
            $out,
            qr/incomplete[ ]upstream[ ]macro[ ]patch/x,
            'OpenSSL adaptation reports missing source context'
        );
    }
    write_file( $macro_patch, $macro_source );
    return;
}

sub validation_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $validation =
      File::Spec->catfile( $tmp, '.github', 'workflows', 'validation.yml' );
    open my $validation_fh, '<', $validation
      or BAIL_OUT("read sanitizer fixture: $!");
    my $validation_source = do { local $/ = undef; <$validation_fh> };
    close $validation_fh or BAIL_OUT("close sanitizer fixture: $!");
    for my $timer_contract (
        'tests/check-timer-cancellation.cmake',
        'tests/test-timer-cancellation-contract.cmake'
      )
    {
        my $candidate = $validation_source;
        ok(
            $candidate =~ s/\Q$timer_contract\E/missing-timer-contract.cmake/x,
            'timer workflow mutation changes the actual command'
        );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'timer policy and mutations must run independently' );
        like(
            $out,
            qr/missing[ ]independent[ ]timer[ ]API[ ]contract/x,
            'missing early timer guard is diagnosed'
        );
    }
    write_file( $validation, $validation_source );
    for my $boundary (
        [ "if: matrix.name == 'tsan'", "if: matrix.name == 'ubsan'" ],
        [
            '"-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -Wl,--build-id=sha1"',
            '"-DCMAKE_EXE_LINKER_FLAGS=-Wl,--build-id=sha1"'
        ],
        [
            '"${sanitizer_flags[@]}" "${crypto_flags[@]}"',
            '"${sanitizer_flags[@]}"'
        ],
        [ "if: always() && matrix.name == 'tsan'", 'if: success()' ]
      )
    {
        my ( $before, $after ) = @{$boundary};
        my $candidate = $validation_source;
        ok(
            $candidate =~ s/\Q$before\E/$after/x,
            'TSan matrix mutation changes a real boundary'
        );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'TSan matrix must select and retain instrumented crypto' );
        like(
            $out,
            qr/shared[ ]TSan[ ]crypto[ ]boundary/x,
            'TSan matrix guard identifies its boundary'
        );
    }
    write_file( $validation, $validation_source );
    for my $missing (
        'build-sanitizers/tests/test-i2ptunnel-stop',
        'test-i2np-dispatch-policy test-tui-ipc-regression',
        'build-sanitizers/tests/test-ntcp2-session-confirmed-payload',
        'sanitizer-evidence/revision.txt',
        'sha256sum "$image_path"',
        'sanitizer-evidence/images.sha256'
      )
    {
        my $candidate = $validation_source;
        ok(
            $candidate =~ s/\Q$missing\E/missing-evidence/gx,
            'removed a real sanitizer evidence boundary'
        );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects missing sanitizer evidence' );
        like(
            $out,
            qr/sanitizer[ ].*evidence[ ]missing/x,
            'sanitizer evidence diagnostic identifies the gap'
        );
    }
    write_file( $validation, $validation_source );
    for my $missing (
        '2>&1 | tee sanitizer-configure.log',
        '2>&1 | tee sanitizer-build.log',
        'build-sanitizers/CMakeCache.txt',
        'build-sanitizers/CMakeFiles/CMakeConfigureLog.yaml'
      )
    {
        my $candidate = $validation_source;
        my $changed   = $candidate =~ s/\Q$missing\E/missing-build-evidence/gx;
        ok( $changed,
            'sanitizer mutation removes an actual evidence boundary' );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'sanitizer build failure must preserve diagnostics' );
        like(
            $out,
            qr/sanitizer[ ]build[ ]evidence[ ]missing/x,
            'sanitizer capture diagnostic'
        );
    }
    for my $log_name ( 'sanitizer-configure.log', 'sanitizer-build.log',
        'sanitizer-evidence' )
    {
        my $candidate = $validation_source;
        my $changed   = $candidate =~ s/^[ \t]*\Q$log_name\E[ \t]*\n//mx;
        ok( $changed, 'sanitizer upload mutation preserves evidence creation' );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'sanitizer capture requires artifact publication' );
        my $kind     = $log_name eq 'sanitizer-evidence' ? 'identity' : 'build';
        my $expected = "sanitizer $kind evidence missing: upload";
        like( $out, qr/\Q$expected\E/x, 'sanitizer upload diagnostic' );
    }
    for my $boundary (
        [ 'Build and run sanitizer CTest matrix',     'set -euo pipefail' ],
        [ 'Record sanitizer reproduction identities', 'if: always()' ],
        [ 'Record sanitizer reproduction identities', 'set -euo pipefail' ],
        [ 'Upload sanitizer test logs',               'if: always()' ]
      )
    {
        my ( $step, $operand ) = @{$boundary};
        my $candidate    = $validation_source;
        my $step_heading = qr/ ^ [ \t]* - [ ] name: /mx;
        my $changed      = $candidate =~
s{($step_heading[ ]\Q$step\E\n(?:(?!$step_heading).)*?)\Q$operand\E}{$1 . 'missing-failure-boundary'}msex;
        ok( $changed, 'sanitizer failure-boundary mutation is effective' );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'sanitizer pipeline and unconditional evidence steps are required'
        );
        my $kind =
          $step eq 'Record sanitizer reproduction identities'
          ? 'identity'
          : 'build';
        my $expected = "sanitizer $kind evidence missing";
        like( $out, qr/\Q$expected\E/x,
            'sanitizer failure-boundary diagnostic' );
    }
    write_file( $validation, $validation_source );
    for my $missing (
        'perl tools/scripts/check-doc-links.pl docs',
        'perl tools/tests/maintenance-checkers.t',
        q{perl android/tools/check-android-jni-symbols.pl --root "$PWD"},
        'perl scripts/packaging/check-packaging-inventory.pl'
      )
    {
        my $candidate = $validation_source;
        ok(
            $candidate =~ s/\Q$missing\E/echo missing-contract/gx,
            'validation lane mutation removes a pinned compile-free command'
        );
        write_file( $validation, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'workflow checker pins the compile-free static commands' );
        like(
            $out,
            qr/Perl[ ]knowledge[ ]contract[ ]missing/x,
            'missing compile-free command is diagnosed'
        );
    }
    write_file( $validation, $validation_source );
    my $newline_inventory = $validation_source;
    $newline_inventory =~ s/git[ ]ls-files[ ]-z/git ls-files/gx;
    write_file( $validation, $newline_inventory );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'workflow checker rejects newline-delimited source inventory' );
    like(
        $out,
        qr/NUL-delimited[ ]Perl[ ]inventory[ ]missing/x,
        'inventory diagnostic requires filename-safe source handling'
    );
    write_file( $validation, $validation_source );

    return;
}

sub linux_build_action_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $linux_action = File::Spec->catfile( $tmp, '.github', 'actions',
        'linux-openssl-build', 'action.yml' );
    my $linux_source = read_fixture_file($linux_action);
    for my $missing (
        q{STRICT_WARNINGS: ${{ inputs.warnings_as_errors }}},
        q{-DI2PD_WARNINGS_AS_ERRORS="$STRICT_WARNINGS"}
      )
    {
        my $candidate = $linux_source;
        my $changed   = $candidate =~ s/\Q$missing\E/missing-strict-warnings/gx;
        ok( $changed, 'strict warnings mutation removes an actual boundary' );
        write_file( $linux_action, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'strict warnings must reach environment and CMake' );
        like(
            $out,
            qr/strict[ ]warnings[ ]chain[ ]missing/x,
            'strict chain diagnostic'
        );
    }
    write_file( $linux_action, $linux_source );
    my $focused_step   = 'Run I2PSnark compatibility regressions';
    my $focused_header = "    - name: $focused_step\n";
    my $focused_gate =
        $focused_header
      . q{      if: ${{ !cancelled() && steps.native_build.outcome == 'success' }}}
      . "\n";
    my $blocked_focus = $linux_source;
    ok(
        $blocked_focus =~ s/\Q$focused_gate\E/$focused_header/x,
        'Linux mutation removes the focused test prerequisite gate'
    );
    write_file( $linux_action, $blocked_focus );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'Linux focused tests must survive broad suite failure' );
    like(
        $out,
        qr/independent[ ]native[ ]evidence[ ]missing:[ ]\Q$focused_step\E/x,
        'Linux prerequisite diagnostic identifies the affected phase'
    );
    write_file( $linux_action, $linux_source );

    for my $branch ( 3, 4 ) {
        my $workflow = File::Spec->catfile( $tmp, '.github', 'workflows',
            "build-linux-openssl$branch.yml" );
        my $original = read_fixture_file($workflow);
        my $forwarding =
q{warnings_as_errors: ${{ inputs.warnings_as_errors && 'ON' || 'OFF' }}};
        my $candidate = $original;
        my $changed =
          $candidate =~ s/\Q$forwarding\E/missing-strict-forwarding/gx;
        ok( $changed, 'each branch actually forwards the dispatch choice' );
        write_file( $workflow, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'dropped branch forwarding fails' );
        like(
            $out,
            qr/strict[ ]warnings[ ]forwarding[ ]missing/x,
            'forwarding diagnostic'
        );
        write_file( $workflow, $original );
    }
    for my $missing (
        '2>&1 | tee configure.log',
        '2>&1 | tee build.log',
        'build-output/CMakeFiles/CMakeConfigureLog.yaml',
        'if: always()'
      )
    {
        my $candidate = $linux_source;
        my $changed   = $candidate =~ s/\Q$missing\E/missing-build-evidence/gx;
        ok( $changed, 'negative fixture removes an actual evidence boundary' );
        write_file( $linux_action, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects lost compiler evidence' );
        like(
            $out,
            qr/build[ ]evidence[ ]missing/x,
            'evidence diagnostic identifies capture or upload boundary'
        );
    }
    write_file( $linux_action, $linux_source );
    for my $log_name ( 'configure.log', 'build.log' ) {
        my $candidate = $linux_source;
        my $changed   = $candidate =~ s/^[ \t]*\Q$log_name\E[ \t]*\n//mx;
        ok( $changed, 'negative fixture removes upload entry only' );
        write_file( $linux_action, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'capture alone cannot satisfy artifact preservation' );
        like(
            $out,
            qr/build[ ]evidence[ ]missing:[ ]upload/x,
            'upload diagnostic is independent of pipeline capture'
        );
    }
    my $without_pipefail = $linux_source;
    $without_pipefail =~ s/set[ ]-euo[ ]pipefail/set -eu/gx;
    write_file( $linux_action, $without_pipefail );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'tee must not hide a failed configure or compiler' );
    like( $out, qr/pipeline[ ]failure[ ]propagation/x, 'pipefail diagnostic' );
    write_file( $linux_action, $linux_source );

    return;
}

sub agent_maintenance_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my $workflows = File::Spec->catdir( $tmp, '.github', 'workflows' );
    my @commands = (
        'prove -v tests/agent_knowledge_validator/test_validator.t',
        'prove -v tests/agent_knowledge_validator/test_workstreams.t',
        'perl scripts/validate-agent-knowledge.pl --scope worktree',
        'perl tools/scripts/check-doc-links.pl docs',
        'perl tools/scripts/check-doxygen-params.pl',
        'perl tools/tests/maintenance-checkers.t',
        'cmake -DPROJECT_ROOT="$PWD" -P tests/check-packaging.cmake'
    );
    for my $file (qw(agent-maintenance.yml validation.yml)) {
        my $path   = File::Spec->catfile( $workflows, $file );
        my $source = read_fixture_file($path);
        for my $missing (@commands) {
            my $candidate = $source;
            ok(
                $candidate =~ s/\Q$missing\E/echo missing-contract/gx,
                "removed $missing from $file"
            );
            write_file( $path, $candidate );
            my ( $code, $out ) = run_checker($checker);
            is( $code, 1, "reject missing Perl knowledge coverage in $file" );
            like(
                $out,
                qr/Perl[ ]knowledge[ ]contract[ ]missing/x,
                'missing Perl gate diagnostic identifies the contract'
            );
        }
        write_file( $path, $source );
    }
    my $validation = File::Spec->catfile( $workflows, 'validation.yml' );
    my $original = read_fixture_file($validation);
    for my $case (qw(test_validator.t test_workstreams.t)) {
        my $candidate = $original;
        my $path      = "tests/agent_knowledge_validator/$case";
        ok(
            $candidate =~ s/^[ \t]*\Q$path\E[ \t]+\\\n//mx,
            "removed only the Perl quality continuation for $case"
        );
        write_file( $validation, $candidate );
        my ( $status, $diagnostic ) = run_checker($checker);
        is( $status, 1, 'independent quality coverage is mandatory' );
        like(
            $diagnostic,
            qr/Perl[ ]quality[ ]suite[ ]missing:[ ]\Q$path\E/x,
            'quality diagnostic identifies the missing test'
        );
    }
    write_file( $validation, $original );
    my $maintenance = File::Spec->catfile( $workflows, 'agent-maintenance.yml' );
    my $maintenance_source = read_fixture_file($maintenance);
    write_file( $maintenance,
        $maintenance_source . "      - run: python3 obsolete-checker.py\n" );
    my ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'maintenance gate cannot reintroduce an alternate runtime' );
    like(
        $out,
        qr/interpreter[ ]policy[ ]requires[ ]Perl/x,
        'runtime rejection identifies the interpreter policy'
    );
    write_file( $maintenance, $maintenance_source );
    return;
}

sub packaging_workflow_fixtures {
    my ( $tmp, $checker ) = @_;
    my ( $code, $out );
    my $workflows = File::Spec->catdir( $tmp, '.github', 'workflows' );
    my $packaging = File::Spec->catfile( $workflows, 'packaging.yml' );
    my $rpm       = File::Spec->catfile( $workflows, 'rpm-distribution.yml' );
    my $debian    = File::Spec->catfile( $workflows, 'debian-derivatives.yml' );
    my $arch      = File::Spec->catfile( $workflows, 'arch-artix.yml' );
    my $repro =
      File::Spec->catfile( $workflows, 'apparmor-reproducibility.yml' );
    my $homebrew = File::Spec->catfile( $workflows, 'homebrew-formula.yml' );
    my $metadata = File::Spec->catfile( $workflows, 'packaging-metadata.yml' );
    my $packaging_source = read_fixture_file($packaging);
    my $rpm_source       = read_fixture_file($rpm);
    my $debian_source    = read_fixture_file($debian);
    my $arch_source      = read_fixture_file($arch);
    my $repro_source     = read_fixture_file($repro);
    my $homebrew_source  = read_fixture_file($homebrew);
    my $metadata_source  = read_fixture_file($metadata);

    for my $mutation (
        [
            $packaging,
            $packaging_source,
            'perl tools/scripts/check-workflows.pl',
            'echo missing-workflow-checker',
            'service-contracts missing checker/shell validation'
        ],
        [
            $packaging, $packaging_source, 'apparmor_parser -Q -T',
            'true',     'service-contracts missing checker/shell validation'
        ],
        [
            $packaging,
            $packaging_source,
            'contrib/ci/reproducibility-compare.sh',
            'contrib/ci/missing-helper.sh',
            'shellcheck list missing helper'
        ],
        [
            $packaging,
            $packaging_source,
            'contrib/ci/unix-port-test.sh',
            'contrib/ci/missing-helper.sh',
            'shellcheck list missing helper'
        ],
        [
            $packaging,
            $packaging_source,
            'contrib/ci/linux-worker-tests.sh',
            'contrib/ci/missing-worker-helper.sh',
            'shellcheck list missing helper'
        ],
        [
            $packaging,
            $packaging_source,
'for manager in systemd openrc runit s6 s6-rc shepherd sysvinit dinit; do',
'for manager in systemd openrc runit s6 s6-rc shepherd sysvinit; do',
            'service-install-matrix missing manager contract'
        ],
      )
    {
        my ( $path, $source, $before, $after, $diagnostic ) = @{$mutation};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/gx,
            'packaging fixture changes a real workflow contract' );
        write_file( $path, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects packaging contract drift' );
        like( $out, qr/\Q$diagnostic\E/x,
            'packaging diagnostic identifies the changed contract' );
        write_file( $path, $source );
    }

    my $reject_dinit = $packaging_source;
    ok(
        $reject_dinit =~
          s/\Qfor manager in upstart; do\E/for manager in dinit upstart; do/x,
        'packaging fixture restores dinit to the rejected sample list'
    );
    write_file( $packaging, $reject_dinit );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'workflow checker rejects treating dinit as an uninstalled sample' );
    like(
        $out,
        qr{\Qservice-install-matrix must reject only upstart\E}x,
        'dinit sample diagnostic is explicit'
    );
    write_file( $packaging, $packaging_source );

    for my $entry (
        [ 'run_vm', "input 'run_vm' must be boolean with default false" ],
        [
            'run_atomic_vm',
            "input 'run_atomic_vm' must be boolean with default false"
        ],
        [
            'atomic_tcg',
            "input 'atomic_tcg' must be boolean with default false"
        ]
      )
    {
        my ( $name, $diagnostic ) = @{$entry};
        my $candidate = $rpm_source;
        my $body      = qr/(?:[ ]{8}[^\n]*\n)*?/x;
        my $pattern = qr/(^[ ]{6}\Q$name\E:\n${body}[ ]{8}default:[ ])false/mx;
        ok(
            $candidate =~ s/$pattern/${1}true/x,
            "rpm fixture changes $name default"
        );
        write_file( $rpm, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker requires opt-in VM defaults' );
        like( $out, qr/\Q$diagnostic\E/x,
            'VM opt-in diagnostic identifies the unsafe default' );
        write_file( $rpm, $rpm_source );
    }
    for my $mutation (
        [
            '(inputs.run_atomic_vm)',
            '(inputs.run_vm)',
            'Fedora Atomic VM job must be opt-in and require KVM'
        ],
        [
            'validation=capability-report-only',
            'validation=skipped',
            'vm-capability missing runner capability evidence'
        ],
        [
            'bash contrib/ci/prepare-source-archive.sh dist',
            'bash contrib/ci/other-archive.sh dist',
            'rpm-build missing source/date propagation'
        ]
      )
    {
        my ( $before, $after, $diagnostic ) = @{$mutation};
        my $candidate = $rpm_source;
        ok(
            $candidate =~ s/\Q$before\E/$after/gx,
            'rpm fixture changes a real VM/source contract'
        );
        write_file( $rpm, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'workflow checker rejects unsafe or nondeterministic RPM job' );
        like( $out, qr/\Q$diagnostic\E/x,
            'RPM diagnostic identifies the changed contract' );
        write_file( $rpm, $rpm_source );
    }

    for my $mutation (
        [
            $debian,
            $debian_source,
            'MODE: upgrade-lifecycle',
            'MODE: full',
"debian-derivatives.yml: packaging workflow contract missing 'MODE: upgrade-lifecycle'"
        ],
        [
            $arch,
            $arch_source,
            'artixlinux/artixlinux:base-dinit',
            'artixlinux/artixlinux:base-missing',
"arch-artix.yml: packaging workflow contract missing 'artixlinux/artixlinux:base-dinit'"
        ],
        [
            $repro,
            $repro_source,
            'MODE=repro-build',
            'MODE=full',
"apparmor-reproducibility.yml: packaging workflow contract missing 'MODE=repro-build'"
        ],
        [
            $repro,
            $repro_source,
            'diffoscope',
            'true',
"apparmor-reproducibility.yml: packaging workflow contract missing 'diffoscope'"
        ]
      )
    {
        my ( $path, $source, $before, $after, $diagnostic ) = @{$mutation};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/gx,
            'new workflow fixture changes a real packaging contract' );
        write_file( $path, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects new packaging workflow drift' );
        like( $out, qr/\Q$diagnostic\E/x,
            'new workflow diagnostic identifies the missing contract' );
        write_file( $path, $source );
    }

    my $unpinned = $arch_source;
    ok(
        $unpinned =~ s/actions\/checkout\@[0-9a-f]{40}/actions\/checkout\@v7/x,
        'workflow fixture unpins the checkout action'
    );
    write_file( $arch, $unpinned );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires full-SHA action pins' );
    like(
        $out,
        qr{\Qaction reference must be pinned to a full 40-hex commit SHA\E}x,
        'action pin diagnostic names the unpinned reference'
    );
    write_file( $arch, $arch_source );

    my $no_credentials = $arch_source;
    ok(
        $no_credentials =~ s/^[ ]+persist-credentials:[ ]false\n//mx,
        'workflow fixture removes checkout credential suppression'
    );
    write_file( $arch, $no_credentials );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'workflow checker requires checkout credentials to be unset' );
    like(
        $out,
        qr{\Qactions/checkout must set persist-credentials: false\E}x,
        'checkout credential diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $upload_marker = "\n      - name: Upload Arch/Artix package evidence\n";
    my $published     = $arch_source;
    ok(
        $published =~
          s/\Q$upload_marker\E/          git push origin HEAD$upload_marker/x,
        'workflow fixture inserts a publication command'
    );
    write_file( $arch, $published );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker forbids automatic publication commands' );
    like(
        $out,
        qr{\Qautomatic package/repository publication is forbidden\E}x,
        'publication diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $interpolated = $arch_source;
    my $set_e        = "\n          set -euo pipefail\n";
    ok(
        $interpolated =~
          s/\Q$set_e\E/$set_e          echo "\${{ inputs.pinned_images }}"\n/x,
        'workflow fixture interpolates an input directly into a run block'
    );
    write_file( $arch, $interpolated );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1,
        'workflow checker forbids direct input interpolation in run' );
    like(
        $out,
        qr{\Qrun command must not interpolate inputs directly\E}x,
        'input interpolation diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $continued = $arch_source;
    ok(
        $continued =~
s/\Q$upload_marker\E/$upload_marker        continue-on-error: true\n/x,
        'workflow fixture adds a continue-on-error flag'
    );
    write_file( $arch, $continued );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker still forbids continue-on-error' );
    like(
        $out,
        qr{\Qcontinue-on-error is forbidden\E}x,
        'continue-on-error diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    for my $mutation (
        [
            $homebrew,
            $homebrew_source,
            '--tap-formula "$HOMEBREW_TAP_DIR/Formula/openi2pd.rb"',
            '--tap-formula ""',
            'homebrew-formula.yml: formula maintenance contract missing'
        ],
        [
            $homebrew,
            $homebrew_source,
            'config_dir="$prefix/etc/i2pd"',
            'config_dir="$prefix/etc/openi2pd"',
            'homebrew-formula.yml: formula must not accept noncanonical path'
        ],
        [
            $metadata,
            $metadata_source,
            'git add -N -- "${untracked[@]}"',
            'true',
            'packaging-metadata.yml: metadata maintenance contract missing'
        ],
      )
    {
        my ( $path, $source, $before, $after, $diagnostic ) = @{$mutation};
        my $candidate = $source;
        ok( $candidate =~ s/\Q$before\E/$after/gx,
            'maintenance fixture changes a real Homebrew/metadata contract' );
        write_file( $path, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1, 'workflow checker rejects Homebrew/metadata drift' );
        like( $out, qr/\Q$diagnostic\E/x,
            'Homebrew/metadata diagnostic identifies the changed contract' );
        write_file( $path, $source );
    }

    my $inline_write = $arch_source;
    ok(
        $inline_write =~
s/^permissions:\n[ ]{2}contents:[ ]read$/permissions: { contents: write }/mx,
        'workflow fixture adds an inline write permissions mapping'
    );
    write_file( $arch, $inline_write );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker rejects inline write permissions' );
    like(
        $out,
        qr/write[ ]GitHub[ ]Actions[ ]permissions[ ]are[ ]forbidden/x,
        'inline write permission diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    for my $scalar ( '>', '>-', '|+', '|2', '|2-' ) {
        my $candidate = $arch_source;
        my $step =
            "      - name: Folded input fixture\n"
          . "        run: $scalar\n"
          . q{          echo "${{ inputs.pinned_images }}"} . "\n";
        ok(
            $candidate =~ s/\Q$upload_marker\E/\n$step$upload_marker/x,
            "workflow fixture inserts block scalar $scalar input interpolation"
        );
        write_file( $arch, $candidate );
        ( $code, $out ) = run_checker($checker);
        is( $code, 1,
            'block scalar forms cannot bypass input interpolation policy' );
        like(
            $out,
            qr/run[ ]command[ ]must[ ]not[ ]interpolate[ ]inputs[ ]directly/x,
            'block scalar input interpolation is diagnosed'
        );
    }
    write_file( $arch, $arch_source );

    my $event_input = $arch_source;
    my $event_step =
        "      - name: Event input fixture\n"
      . q{        run: echo "${{ github.event.inputs.pinned_images }}"} . "\n";
    ok( $event_input =~ s/\Q$upload_marker\E/\n$event_step$upload_marker/x,
        'workflow fixture interpolates github.event.inputs' );
    write_file( $arch, $event_input );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'github.event.inputs interpolation is rejected' );
    like(
        $out,
        qr/run[ ]command[ ]must[ ]not[ ]interpolate[ ]inputs[ ]directly/x,
        'event input interpolation diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $continued_publish = $arch_source;
    my $publication_step =
        "      - name: Continued publication fixture\n"
      . "        run: |\n"
      . "          git \\\n"
      . "            push origin HEAD\n";
    ok(
        $continued_publish =~
          s/\Q$upload_marker\E/\n$publication_step$upload_marker/x,
        'workflow fixture splits a publication command over a continuation'
    );
    write_file( $arch, $continued_publish );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'continued publication commands are rejected' );
    like(
        $out,
        qr{\Qautomatic package/repository publication is forbidden\E}x,
        'continued publication diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $missing_marker = $arch_source;
    ok( $missing_marker =~ s/^---\n//mx,
        'workflow fixture removes the YAML document marker' );
    write_file( $arch, $missing_marker );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires the YAML document marker' );
    like(
        $out,
        qr/workflow[ ]missing[ ]YAML[ ]document[ ]marker/x,
        'document marker diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $cancelling = $arch_source;
    ok(
        $cancelling =~
          s/^[ ]{2}cancel-in-progress:[ ]false$/  cancel-in-progress: true/mx,
        'workflow fixture enables cancelling concurrency'
    );
    write_file( $arch, $cancelling );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires non-cancelling concurrency' );
    like(
        $out,
        qr/workflow[ ]must[ ]declare[ ]non-cancelling[ ]concurrency/x,
        'concurrency diagnostic is explicit'
    );
    write_file( $arch, $arch_source );

    my $missing_timeout = $arch_source;
    ok( $missing_timeout =~ s/^[ ]{4}timeout-minutes:[ ]300\n//mx,
        'workflow fixture removes a job timeout' );
    write_file( $arch, $missing_timeout );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'workflow checker requires explicit job timeouts' );
    like(
        $out,
        qr/job[ ]'[^']+'[ ]must[ ]declare[ ]timeout-minutes/x,
        'job timeout diagnostic names the job'
    );
    write_file( $arch, $arch_source );

    my $action_shell = File::Spec->catfile( $tmp, '.github', 'actions',
        'brew-toolchain', 'action.yml' );
    my $action_shell_source = read_fixture_file($action_shell);
    my $without_shell       = $action_shell_source;
    ok(
        $without_shell =~ s/^[ ]{6}shell:[ ]bash\n//mx,
        'action fixture removes an explicit shell declaration'
    );
    write_file( $action_shell, $without_shell );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'composite action run steps require an explicit shell' );
    like(
        $out,
        qr/\Qcomposite action run step must declare an explicit shell\E/x,
        'composite action shell diagnostic is explicit'
    );
    write_file( $action_shell, $action_shell_source );

    # Inline workflow_dispatch syntax cannot declare inputs. Collapsing the
    # block trigger must therefore fail the undeclared-input contract instead
    # of silently accepting empty values.
    my $inline_debian = $debian_source;
    my $dispatch_block = "on:\n  workflow_dispatch:";
    ok( $inline_debian =~ s/\Q$dispatch_block\E/on: [workflow_dispatch]/x,
        'debian fixture collapses the workflow_dispatch block trigger' );
    write_file( $debian, $inline_debian );
    ( $code, $out ) = run_checker($checker);
    is( $code, 1, 'inline trigger leaves referenced inputs undeclared' );
    my $debian_diagnostic =
        'debian-derivatives.yml: inputs.pinned_images '
      . 'is not declared under workflow_dispatch';
    like(
        $out, qr/\Q$debian_diagnostic\E/x,
        'undeclared-input diagnostic names the missing trigger declaration'
    );
    write_file( $debian, $debian_source );
    return;
}

sub read_fixture_file {
    my ($path) = @_;
    open my $fh, '<', $path or BAIL_OUT("read workflow fixture: $!");
    my $text = do { local $/ = undef; <$fh> };
    close $fh or BAIL_OUT("close workflow fixture: $!");
    return $text;
}
workflow_crash_fixtures($root);

# --- check-android-locales.pl plural categories -----------------------
sub write_theme_resources {
    my ( $res, $dirs ) = @_;
    my @themes = qw(system light dark oled);
    my $choices =
        '<string-array name="pref_theme_values" translatable="false">'
      . join( '', map { "<item>$_</item>" } @themes )
      . '</string-array><string-array name="pref_theme_labels">'
      . join( '', map { "<item>\@string/pref_theme_$_</item>" } @themes )
      . '</string-array>';
    for my $tag ( sort keys %$dirs ) {
        my $labels = join '',
          map { qq{<string name="pref_theme_$_">$tag $_</string>} } @themes;
        my $content = $tag eq 'en' ? $choices : q{};
        write_file(
            File::Spec->catfile( $res, $dirs->{$tag}, 'appearance.xml' ),
            "<resources>$labels$content</resources>"
        );
    }
    return;
}

sub android_locale_plural_fixtures {
    my $tmp     = tempdir( CLEANUP => 1 );
    my $android = File::Spec->catdir( $tmp,     'android' );
    my $res     = File::Spec->catdir( $android, 'app', 'src', 'main', 'res' );
    my %dirs    = (
        en      => 'values',
        es      => 'values-es',
        ru      => 'values-ru',
        'zh-CN' => 'values-zh-rCN'
    );
    my %quantities = (
        en      => [qw(one other)],
        es      => [qw(one many other)],
        ru      => [qw(one few many other)],
        'zh-CN' => [qw(other)]
    );
    my %strings = (
        en      => '%1$d items',
        es      => '%1$d elementos',
        ru      => '%1$d элементов',
        'zh-CN' => '%1$d 项'
    );
    my %words = (
        en => { one => 'item',     other => 'items' },
        es => { one => 'elemento', many  => 'elementos', other => 'elementos' },
        ru => {
            one   => 'элемент',
            few   => 'элемента',
            many  => 'элементов',
            other => 'элемента'
        },
        'zh-CN' => { other => '项' }
    );
    my $array_xml =
        '<string-array name="probe_array"><item>%1$d first</item>'
      . '<item>second</item></string-array>';
    my $catalog_xml = sub {
        my ($tag) = @_;
        my $items = join '',
          map { qq{<item quantity="$_">%1\$d $words{$tag}{$_}</item>} }
          @{ $quantities{$tag} };
        return
            qq{<resources><string name="probe">$strings{$tag}</string>}
          . $array_xml
          . qq{<plurals name="probe">$items</plurals></resources>};
    };
    for my $tag (qw(en es ru zh-CN)) {
        write_file( File::Spec->catfile( $res, $dirs{$tag}, 'strings.xml' ),
            $catalog_xml->($tag) );
    }
    write_file(
        File::Spec->catfile( $res, 'xml', 'locales_config.xml' ),
        '<locale-config><locale android:name="en" />'
          . '<locale android:name="es" /><locale android:name="ru" />'
          . '<locale android:name="zh-CN" /></locale-config>'
    );
    write_file(
        File::Spec->catfile( $res, 'values', 'preferences_i2pd_options.xml' ),
        '<resources>'
          . join( '',
            map { qq{<string-array name="$_" translatable="false" />} }
              qw(pref_language_values pref_bandwidth_values pref_loglevel_values)
          )
          . '</resources>'
    );
    write_file(
        File::Spec->catfile(
            $android, 'app', 'src', 'main', 'AndroidManifest.xml'
        ),
        '<manifest android:localeConfig="@xml/locales_config">'
          . '<service android:name="AppLocalesMetadataHolderService" />'
          . '</manifest>'
    );
    my $gradle = File::Spec->catfile( $android, 'app', 'build.gradle' );
    my $valid_filters =
      'androidResources { localeFilters += ["en", "es", "ru", "zh-rCN"] }';
    write_file( $gradle, $valid_filters );
    make_path(
        File::Spec->catdir( $android, 'fastlane', 'metadata', 'android', $_ ) )
      for qw(en-US es-ES ru-RU zh-CN);

    write_theme_resources( $res, \%dirs );
    my ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 0, 'locale checker accepts other-only Chinese plurals' );
    my $appearance = File::Spec->catfile( $res, 'values', 'appearance.xml' );
    my $choices = read_fixture_file($appearance);
    for my $prefix ( '<item>', '@string/pref_theme_' ) {
        my $wrong = $choices;
        ok( $wrong =~ s/\Q$prefix\Eoled/$prefix . 'dark'/ex,
            'duplicate one choice while keeping valid XML' );
        write_file( $appearance, $wrong );
        ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
        is( $code, 1, 'a label or value cannot change its theme index' );
        like( $out, qr/reordered[ ]theme[ ]choices/x, 'theme order error' );
    }
    my $localized_values = $choices;
    ok( $localized_values =~ s/[ ]translatable="false"//x,
        'expose the stored value array to translation' );
    write_file( $appearance, $localized_values );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'stored theme tokens must never be translated' );
    like( $out, qr/pref_theme_values[ ]must[ ]be[ ]translatable=false/x,
        'theme token diagnostic' );
    write_file( $appearance, $choices );

    # Resource names can be distributed across files. The label array
    # stays in the base configuration and resolves localized strings.
    my $split = sub {
        my ($tag) = @_;
        return File::Spec->catfile( $res, $dirs{$tag}, 'feature.xml' );
    };
    for my $tag ( sort keys %dirs ) {
        my $labels = $tag eq 'en'
          ? '<string-array name="labels"><item>@string/extra</item></string-array>'
          : q{};
        write_file( $split->($tag),
                qq{<resources><string name="extra">$strings{$tag}</string>}
              . $labels . '</resources>' );
    }
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 0, 'localized feature files can share a reference array' );
    write_file( $split->('ru'),
        '<resources><string name="probe">Дубль</string></resources>' );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'cross-file duplicates and missing labels fail' );
    like( $out, qr/duplicate[ ]string[ ]probe/x, 'reports duplicate key' );
    like( $out, qr/missing[ ]ru[ ]string[ ]extra/x, 'reports missing key' );
    for my $tag ( sort keys %dirs ) {
        unlink $split->($tag) or croak "unlink locale fixture: $!";
    }

    my $bare_chinese = $valid_filters;
    ok(
        $bare_chinese =~ s/zh-rCN/zh/x,
        'mutated the Gradle resource qualifier'
    );
    write_file( $gradle, $bare_chinese );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects the bare Chinese filter' );
    my $locale_order = qr/ en, \s+ es, \s+ ru, \s+ zh-rCN /x;
    like(
        $out,
        qr/Gradle\s+localeFilters\s+must\s+be\s+ $locale_order /x,
        'Gradle resource qualifier failure is explicit'
    );
    write_file( $gradle, $valid_filters );

    my $zh_path  = File::Spec->catfile( $res, $dirs{'zh-CN'}, 'strings.xml' );
    my $zh_probe = $strings{'zh-CN'};
    write_file( $zh_path,
            qq{<resources><string name="probe">$zh_probe</string>}
          . $array_xml
          . qq{<plurals name="probe"><item quantity="zero">%1\$d 项}
          . qq{</item></plurals></resources>} );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects Chinese catalog missing other' );
    like(
        $out,
        qr/missing[ ]zh-CN[ ]plurals[ ]probe[ ]quantity=other/x,
        'Chinese plural category failure is explicit'
    );

    write_file( $zh_path,
            qq{<resources><string name="probe">$zh_probe</string>}
          . $array_xml
          . qq{<plurals name="probe"><item quantity="one">%1\$d 项}
          . qq{</item><item quantity="other">%1\$d 项</item>}
          . qq{</plurals></resources>} );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects unused Chinese one quantity' );
    like(
        $out,
        qr/unsupported[ ]zh-CN[ ]plurals[ ]probe[ ]quantity=one/x,
        'unused Chinese quantity diagnostic is explicit'
    );
    write_file( $zh_path, $catalog_xml->('zh-CN') );

    my $es_path    = File::Spec->catfile( $res, $dirs{es}, 'strings.xml' );
    my $es_other   = qq{<item quantity="other">%1\$d elementos</item>};
    my $es_many    = qq{<item quantity="many">%1\$d elementos</item>};
    my $es_missing = $catalog_xml->('es');
    ok( $es_missing =~ s/\Q$es_many\E//x, 'removed Spanish many' );
    write_file( $es_path, $es_missing );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'Spanish many is required by Android Lint' );
    like(
        $out,
        qr/missing[ ]es[ ]plurals[ ]probe[ ]quantity=many/x,
        'missing Spanish quantity is diagnosed'
    );

    my $es_few   = qq{<item quantity="few">%1\$d elementos</item>};
    my $es_extra = $catalog_xml->('es');
    ok(
        $es_extra =~ s/\Q$es_other\E/$es_other$es_few/x,
        'mutated Spanish plural with an extra few category'
    );
    write_file( $es_path, $es_extra );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects extra Spanish few quantity' );
    like(
        $out,
        qr/unsupported[ ]es[ ]plurals[ ]probe[ ]quantity=few/x,
        'unused Spanish quantity diagnostic is explicit'
    );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_probe   = qq{<string name="probe">%1\$d elementos</string>};
    my $en_probe   = qq{<string name="probe">%1\$d items</string>};
    my $es_english = $catalog_xml->('es');
    ok(
        $es_english =~ s/\Q$es_probe\E/$en_probe/x,
        'mutated Spanish string to the English source'
    );
    write_file( $es_path, $es_english );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects an untranslated English string' );
    like(
        $out,
        qr/untranslated[ ]es[ ]string[ ]probe/x,
        'untranslated fallback diagnostic names locale and key'
    );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_hyphen =
      qq{<string name="probe">%1\$d elementos (30-86400)</string>};
    my $es_range = $catalog_xml->('es');
    ok(
        $es_range =~ s/\Q$es_probe\E/$es_hyphen/x,
        'mutated Spanish numeric range to an ASCII hyphen'
    );
    write_file( $es_path, $es_range );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects ASCII numeric range hyphens' );
    like(
        $out,
        qr/ASCII[ ]hyphen[ ]range[ ]in[ ]es[ ]string[ ]probe/x,
        'numeric typography diagnostic names locale and key'
    );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_wrong_type  = qq{<string name="probe">%1\$s elementos</string>};
    my $es_placeholder = $catalog_xml->('es');
    ok(
        $es_placeholder =~ s/\Q$es_probe\E/$es_wrong_type/x,
        'mutated Spanish string placeholder type'
    );
    write_file( $es_path, $es_placeholder );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects string placeholder parity drift' );
    like(
        $out,
        qr/placeholder[ ]mismatch[ ]for[ ]es:probe/x,
        'string placeholder mismatch diagnostic is explicit'
    );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_bare_plural = $catalog_xml->('es');
    my $es_bare_other  = qq{<item quantity="other">%s elementos</item>};
    ok(
        $es_bare_plural =~ s/\Q$es_other\E/$es_bare_other/x,
        'mutated Spanish plural to a non-positional placeholder'
    );
    write_file( $es_path, $es_bare_plural );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects non-positional plural placeholders' );
    my $bad_plural = 'non-positional placeholder in es plurals probe:other';
    like( $out, qr/\Q$bad_plural\E/x,
        'plural placeholder diagnostic names locale and quantity' );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_plural_en    = $catalog_xml->('es');
    my $en_plural_other = qq{<item quantity="other">%1\$d items</item>};
    ok(
        $es_plural_en =~ s/\Q$es_other\E/$en_plural_other/x,
        'mutated Spanish plural to the English source'
    );
    write_file( $es_path, $es_plural_en );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects an untranslated English plural' );
    like(
        $out,
        qr/untranslated[ ]es[ ]plurals[ ]probe[ ]quantity=other/x,
        'untranslated plural diagnostic names locale and quantity'
    );
    write_file( $es_path, $catalog_xml->('es') );

    my $es_array = $catalog_xml->('es');
    ok(
        $es_array =~ s/\Q<item>second<\/item>\E//x,
        'mutated Spanish string-array item count'
    );
    write_file( $es_path, $es_array );
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects string-array item count drift' );
    my $bad_array = 'array item count mismatch for es array probe_array';
    like( $out, qr/\Q$bad_array\E/x,
        'array item count diagnostic names locale and array' );
    write_file( $es_path, $catalog_xml->('es') );
    return;
}
android_locale_plural_fixtures();

# --- check-doc-links.pl ----------------------------------------------
sub documentation_link_fixtures {
    my $tmp  = tempdir( CLEANUP => 1 );
    my $docs = File::Spec->catdir( $tmp, 'docs' );
    write_file(
        File::Spec->catfile( $docs, 'index.md' ),
        "# Home\n\n[broken](missing.md)\n"
    );
    my ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 1, 'doc link checker rejects a missing relative target' );
    like(
        $out,
        qr/Missing[ ]relative[ ]documentation[ ]links/x,
        'missing-link diagnostic is emitted'
    );

    write_file( File::Spec->catfile( $docs, 'missing.md' ), "# Present\n" );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 0, 'doc link checker accepts the repaired tree' );
    return;
}
documentation_link_fixtures();

# --- check-doc-nav.pl ------------------------------------------------
sub documentation_navigation_fixtures {
    my $tmp  = tempdir( CLEANUP => 1 );
    my $docs = File::Spec->catdir( $tmp, 'docs' );
    write_file( File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n" );
    write_file( File::Spec->catfile( $docs, 'index.md' ),        "# Home\n" );
    write_file( File::Spec->catfile( $docs, 'extra.md' ),        "# Extra\n" );
    write_file( File::Spec->catfile( $docs, 'README.md' ),       "# Notes\n" );
    write_file( File::Spec->catfile( $docs, 'img', 'logo.png' ), '' );
    write_file( File::Spec->catfile( $docs, 'img', 'favicon.ico' ), '' );
    write_file( File::Spec->catfile( $docs, 'stylesheets', 'brand.css' ), '' );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'logo-horizontal-light.svg'
        ),
        ''
    );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'github', 'banner.svg'
        ),
        ''
    );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'github', 'social-preview.svg'
        ),
        ''
    );

    my ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 1, 'doc navigation checker rejects an unlisted page' );
    like(
        $out,
        qr/unlisted[ ]Markdown/x,
        'unlisted-page diagnostic is emitted'
    );

    write_file(
        File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n  - Extra: extra.md\n"
    );
    ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 0, 'doc navigation checker accepts a listed page' );
    like( $out, qr/\(2[ ]entries,[ ]1[ ]allowlisted\)/x,
        'only present pages outside navigation count as allowlisted' );
    write_file(
        File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n  - Extra: extra.md\n  - Notes: README.md\n"
    );
    ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 0, 'allowlisted pages may appear in navigation' );
    like( $out, qr/\(3[ ]entries,[ ]0[ ]allowlisted\)/x,
        'a page in navigation is not counted twice' );

    write_file( File::Spec->catfile( $docs, 'old.html' ), '<html></html>' );
    ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 1, 'doc navigation checker rejects HTML' );
    like( $out, qr/^HTML[ ]documentation[ ]remains:[ ]old\.html\r?$/mx,
        'HTML has its own diagnostic without a Markdown prefix' );
    return;
}
documentation_navigation_fixtures();

# --- check-android-jni-symbols.pl -------------------------------------
sub android_jni_symbol_fixtures {
    my $tmp  = tempdir( CLEANUP => 1 );
    my $java = File::Spec->catfile(
        $tmp,   'android', 'app', 'src',
        'main', 'java',    'dev', 'uhden',
        'i2pd', 'router',  'I2PD_JNI.java'
    );
    my $header = File::Spec->catfile( $tmp, 'android', 'app', 'src', 'main',
        'cpp', 'dev_uhden_i2pd_router_I2PD_JNI.h' );
    my $native = File::Spec->catfile( $tmp, 'android', 'app', 'src', 'main',
        'cpp', 'i2pd_android.cpp' );

    write_file( $java,
            "package dev.uhden.i2pd.router;\n"
          . "final class I2PD_JNI {\n"
          . "    public static native void probeOne();\n"
          . "}\n" );
    write_file( $header,
            "JNIEXPORT void JNICALL "
          . "Java_dev_uhden_i2pd_router_I2PD_1JNI_probeOne (JNIEnv *, jclass) noexcept;\n"
    );
    write_file( $native,
            "JNIEXPORT void JNICALL "
          . "Java_dev_uhden_i2pd_router_I2PD_1JNI_probeOne (JNIEnv *, jclass) noexcept {}\n"
    );

    my ( $code, $out ) = run_checker( $jni_checker, '--root', $tmp );
    is( $code, 0, 'JNI checker accepts matching declarations and definitions' );

    my $valid_native = read_fixture_file($native);
    for my $parameter ( 'jobject', 'jclass, jint' ) {
        my $candidate = $valid_native;
        ok(
            $candidate =~ s/\bjclass\b/$parameter/x,
            'fixture changes the native ABI'
        );
        write_file( $native, $candidate );
        ( $code, $out ) = run_checker( $jni_checker, '--root', $tmp );
        is( $code, 1, 'JNI checker rejects receiver or parameter drift' );
        like(
            $out,
            qr/C\+\+[ ]definition[ ]signature[ ]mismatch/x,
            'diagnostic identifies the mismatched definition'
        );
    }

    write_file( $native, "// no definition\n" );
    ( $code, $out ) = run_checker( $jni_checker, '--root', $tmp );
    is( $code, 1, 'JNI checker rejects a missing definition' );
    like(
        $out,
        qr/missing[ ]C\+\+[ ]definition/x,
        'missing-definition diagnostic is emitted'
    );

    write_file( $native,
            "JNIEXPORT void JNICALL "
          . "Java_dev_uhden_i2pd_router_I2PD_1JNI_probeTwo (JNIEnv *, jclass) noexcept {}\n"
    );
    ( $code, $out ) = run_checker( $jni_checker, '--root', $tmp );
    is( $code, 1, 'JNI checker rejects an extra definition' );
    like(
        $out,
        qr/has[ ]no[ ]Java[ ]native[ ]declaration/x,
        'extra-definition diagnostic is emitted'
    );
    return;
}
android_jni_symbol_fixtures();

# --- check-android-javadoc.pl -----------------------------------------
sub android_javadoc_fixtures {
    my $tmp     = tempdir( CLEANUP => 1 );
    my $android = File::Spec->catdir( $tmp, 'android' );
    my $java    = File::Spec->catfile(
        $android, 'app', 'src',   'main',
        'java',   'dev', 'uhden', 'i2pd',
        'router', 'Probe.java'
    );

    write_file( $java, '' );
    my ( $empty_code, $empty_out ) =
      run_checker( $javadoc_checker, '--root', $android );
    is( $empty_code, 0, 'empty Java input has no Javadoc defects' );
    unlike( $empty_out, qr/uninitialized/x, 'empty input is handled as EOF' );

    # The manual Gradle Javadoc lane uses -Xdoclint:all -Werror. It
    # rejects raw placeholders, JDK-internal block tags, inline tags
    # used as block tags and mismatched @param names.
    write_file( $java,
            "package dev.uhden.i2pd.router;\n"
          . "class Probe {\n"
          . "    /**\n"
          . "     * Keeps the historic `TORRENT-DETAIL <tunnel> <id>` line.\n"
          . "     */\n"
          . "    static String page(int tunnel) {\n"
          . "        return \"x\";\n"
          . "    }\n"
          . "}\n" );
    my ( $code, $out ) = run_checker( $javadoc_checker, '--root', $android );
    is( $code, 1, 'Javadoc checker rejects a raw angle-bracket placeholder' );
    like(
        $out,
        qr/<tunnel>[ ]is[ ]parsed[ ]as[ ]HTML/x,
        'placeholder diagnostic names the tag'
    );

    write_file( $java,
            "package dev.uhden.i2pd.router;\n"
          . "class Probe {\n"
          . "    /**\n"
          . "     * Keeps the historic {\@code TORRENT-DETAIL <tunnel> <id>} line.\n"
          . "     */\n"
          . "    static String page(int tunnel) {\n"
          . "        return \"x\";\n"
          . "    }\n"
          . "}\n" );
    ( $code, $out ) = run_checker( $javadoc_checker, '--root', $android );
    is( $code, 0, 'Javadoc checker accepts an escaped placeholder' );

    write_file( $java,
            "package dev.uhden.i2pd.router;\n"
          . "class Probe {\n"
          . "    /**\n"
          . "     * Probe.\n"
          . "     *\n"
          . "     * \@param value accepted value\n"
          . "     * \@implNote Runs on the calling thread.\n"
          . "     */\n"
          . "    static void note(String value) {\n"
          . "    }\n"
          . "}\n" );
    ( $code, $out ) = run_checker( $javadoc_checker, '--root', $android );
    is( $code, 1, 'Javadoc checker rejects an unregistered block tag' );
    like(
        $out,
        qr/unknown[ ]tag[ ]\@implNote/x,
        'unregistered-tag diagnostic names the tag'
    );

    write_file( $java,
            "package dev.uhden.i2pd.router;\n"
          . "class Probe {\n"
          . "    /**\n"
          . "     * Probe.\n"
          . "     *\n"
          . "     * \@param data source string\n"
          . "     */\n"
          . "    static void decode(String url) {\n"
          . "    }\n"
          . "}\n" );
    ( $code, $out ) = run_checker( $javadoc_checker, '--root', $android );
    is( $code, 1, 'Javadoc checker rejects a mismatched @param name' );
    like(
        $out,
        qr/\@param[ ]data[ ]is[ ]not[ ]a[ ]parameter/x,
        'mismatched-parameter diagnostic is emitted'
    );
    return;
}
android_javadoc_fixtures();

# --- Doxygen partial parameter documentation -------------------------
# The source-docs lane fails on a documented function that names some
# parameters with @param and leaves others out.
#
# WARN_NO_PARAMDOC is off, so a block with no @param at all is
# intentionally accepted.
sub doxygen_partial_parameter_fixtures {
    my $tmp    = tempdir( CLEANUP => 1 );
    my $header = File::Spec->catfile( $tmp, 'libi2pd', 'probe.h' );
    write_file( $header,
            "class Probe {\n"
          . "public:\n"
          . "    /// Encode.\n"
          . "    /// \@param highY selects.\n"
          . "    bool Encode (const uint8_t * key, uint8_t * encoded, bool highY = false) const;\n"
          . "    /// No parameter documentation at all.\n"
          . "    bool Ignored (int a, int b) const;\n"
          . "};\n" );
    my ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1, 'Doxygen checker rejects partial parameter docs' );
    like(
        $out,
        qr/undocumented[ ]parameter\(s\):[ ]key,[ ]encoded/x,
        'missing-parameter diagnostic names the parameters'
    );

    write_file( $header,
            "class Probe {\n"
          . "public:\n"
          . "    /// Encode.\n"
          . "    /// \@param key input key.\n"
          . "    /// \@param encoded output bytes.\n"
          . "    /// \@param highY selects.\n"
          . "    bool Encode (const uint8_t * key, uint8_t * encoded, bool highY = false) const;\n"
          . "    /// No parameter documentation at all.\n"
          . "    bool Ignored (int a, int b) const;\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0, 'Doxygen checker accepts complete and undocumented blocks' );

    # Unnamed type operands count toward arity but need no @param.
    write_file( $header, <<'CPP' );
/// JNI-style entry point.
/// @param env caller environment.
/// @param named actual operand.
/// @param callback completion function.
void Probe(JNIEnv * env, jclass, const Widget, const ns::Widget,
    unsigned long int, long double, struct Context, enum class Mode,
    ns::Widget named, void (*callback)(int));
CPP
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0,
        'unnamed type operands do not become phantom parameter names' );
    write_file( $header, <<'CPP' );
/// Entry point.
/// @param env caller environment.
void Probe(JNIEnv * env, jclass, const ns::Widget missing,
    unsigned long count, void (*callback)(int));
CPP
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1, 'named operands still require documentation' );
    like( $out, qr/missing|count|callback/x,
        'named parameter diagnostic remains' );

    # A name missing from the declaration is the inverse defect: Doxygen
    # reports "argument ... is not found in the argument list".
    #
    # Array parameters must still yield their identifier.
    write_file( $header,
            "class Probe {\n"
          . "public:\n"
          . "    /// Encode.\n"
          . "    /// \@param key wrong name.\n"
          . "    /// \@param encoded output bytes.\n"
          . "    bool Encode (uint8_t * encoded);\n"
          . "    /// Load.\n"
          . "    /// \@param argc count.\n"
          . "    /// \@param argv vector.\n"
          . "    bool Load (int argc, char * argv[]);\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1,
        'Doxygen checker rejects a documented name not in the declaration' );
    like(
        $out,
        qr/not[ ]in[ ]the[ ]declaration:[ ]key/x,
        'undeclared-parameter diagnostic names the parameter'
    );

    write_file( $header,
            "class Probe {\n"
          . "public:\n"
          . "    /// Load.\n"
          . "    /// \@param argc count.\n"
          . "    /// \@param argv vector.\n"
          . "    bool Load (int argc, char * argv[]);\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0, 'Doxygen checker accepts an array parameter identifier' );
    return;
}
doxygen_partial_parameter_fixtures();

# --- Doxygen duplicated parameter documentation ----------------------
# Doxygen merges member declaration and definition documentation. A
# parameter documented on both sides is reported twice and aborts the
# source-docs lane.
#
# The same name twice in one block is a defect too.
sub doxygen_duplicate_parameter_fixtures {
    my $tmp    = tempdir( CLEANUP => 1 );
    my $header = File::Spec->catfile( $tmp, 'libi2pd', 'probe.h' );
    my $source = File::Spec->catfile( $tmp, 'libi2pd', 'probe.cpp' );

    write_file( $header,
            "namespace i2p\n{\nclass Probe\n{\npublic:\n"
          . "    /// Load.\n"
          . "    /// \@param priv input scalar.\n"
          . "    /// \@param force re-derive.\n"
          . "    bool Load (const uint8_t * priv, bool force) const;\n"
          . "};\n}\n" );
    write_file( $source,
            "namespace i2p\n{\n" . "/**\n"
          . " * \@brief Load the scalar.\n"
          . " * \@param priv input scalar.\n"
          . " * \@param force re-derive.\n" . " */\n"
          . "bool Probe::Load (const uint8_t * priv, bool force) const\n"
          . "{\n"
          . "    return priv && force;\n"
          . "}\n}\n" );

    my ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1,
        'Doxygen checker rejects a definition repeating header @param docs' );
    my $duplicate = q{duplicate @param documentation for Load};
    like( $out, qr/\Q$duplicate\E/x,
        'declaration/definition duplicate names the function' );
    like(
        $out,
        qr/probe\.h:\d+[ ]already[ ]documents[ ]it/x,
        'duplicate diagnostic points at the declaration'
    );

    # The definition owns the parameter contract when the declaration
    # has none. This is the supported split and must stay accepted.
    write_file( $header,
            "namespace i2p\n{\nclass Probe\n{\npublic:\n"
          . "    bool Load (const uint8_t * priv, bool force) const;\n"
          . "};\n}\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0,
        'Doxygen checker accepts a definition that owns the @param docs' );

    # A same-named local helper with another parameter count is a
    # different entity. Its @param block is not a duplicate declaration.
    write_file( $header,
            "namespace i2p\n{\n"
          . "/// Free helper.\n"
          . "/// \@param priv input scalar.\n"
          . "/// \@param force re-derive.\n"
          . "bool Load (const uint8_t * priv, bool force);\n}\n" );
    write_file( $source,
            "namespace i2p\n{\n" . "/**\n"
          . " * \@brief Local helper with an extra context.\n"
          . " * \@param ctx provider context.\n"
          . " * \@param priv input scalar.\n"
          . " * \@param force re-derive.\n" . " */\n"
          . "static bool Load (int ctx, const uint8_t * priv, bool force)\n"
          . "{\n"
          . "    return ctx != 0 && priv && force;\n"
          . "}\n}\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0,
        'Doxygen checker accepts a same-named helper with another arity' );

    # The same parameter documented twice inside one block is fatal even
    # without a second declaration to merge with.
    write_file( $header,
            "class Probe\n{\npublic:\n"
          . "    /// Encode.\n"
          . "    /// \@param key input key.\n"
          . "    /// \@param key repeated entry.\n"
          . "    bool Encode (const uint8_t * key) const;\n"
          . "};\n" );
    write_file( $source, "// no definition\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1,
        'Doxygen checker rejects the same @param name twice in one block' );
    my $repeated_parameter =
      q{duplicate @param 'key' in one documentation block};
    like( $out, qr/\Q$repeated_parameter\E/x,
        'in-block duplicate names the parameter' );
    return;
}
doxygen_duplicate_parameter_fixtures();

# --- Doxygen unresolved cross-references ------------------------------
# Doxygen reports an unknown \ref target as a doc error. WARN_AS_ERROR
# makes it fatal.
#
# A type, namespace, macro or callable resolves. A generic data-member
# name such as `mutex` does not and must stay in backticks.
sub doxygen_reference_fixtures {
    my $tmp    = tempdir( CLEANUP => 1 );
    my $header = File::Spec->catfile( $tmp, 'libi2pd', 'probe.h' );

    write_file( $header,
            "enum class StorageArtifact { A };\n"
          . "class Probe\n{\npublic:\n"
          . "    /// Writes under \@ref mutex.\n"
          . "    bool Operate (int value);\n"
          . "};\n" );
    my ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1, 'Doxygen checker rejects an unresolved \@ref target' );
    my $unknown_reference = q{unresolved @ref target 'mutex'};
    like( $out, qr/\Q$unknown_reference\E/x,
        'unresolved-reference diagnostic names the target' );

    write_file( $header,
            "enum class StorageArtifact { A };\n"
          . "class Probe\n{\npublic:\n"
          . "    /// Uses \@ref StorageArtifact and \@ref Operate; the member"
          . " \`mutex\` stays in backticks.\n"
          . "    bool Operate (int value);\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0, 'Doxygen checker accepts type and callable references' );
    return;
}
doxygen_reference_fixtures();

# --- Doxygen command balance and Javadoc inline tags ------------------
# `{\@code x}` is Javadoc syntax. Doxygen treats `@code` as an opening
# block and aborts at the end of the comment.
#
# A real @code/@endcode pair passes; unclosed @verbatim is rejected.
sub doxygen_block_command_fixtures {
    my $tmp    = tempdir( CLEANUP => 1 );
    my $header = File::Spec->catfile( $tmp, 'libi2pd', 'probe.h' );

    write_file( $header,
            "class Probe\n{\npublic:\n"
          . "    /// Returns {\@code ok}.\n"
          . "    bool Run ();\n"
          . "};\n" );
    my ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1, 'Doxygen checker rejects a Javadoc inline tag' );
    my $inline_tag = q{Javadoc inline tag in a C/C++ comment};
    like( $out, qr/\Q$inline_tag\E/x,
        'inline-tag diagnostic names the correct replacement' );

    write_file( $header,
            "class Probe\n{\npublic:\n"
          . "    /// Returns `ok`.\n"
          . "    /// \@code\n"
          . "    /// value = 1;\n"
          . "    /// \@endcode\n"
          . "    bool Run ();\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 0, 'Doxygen checker accepts a balanced code block' );

    write_file( $header,
            "class Probe\n{\npublic:\n"
          . "    /// \@verbatim\n"
          . "    /// text\n"
          . "    bool Run ();\n"
          . "};\n" );
    ( $code, $out ) = run_checker( $doxygen_checker, '--root', $tmp );
    is( $code, 1, 'Doxygen checker rejects an unclosed verbatim block' );
    my $unbalanced = q{unbalanced @verbatim};
    like( $out, qr/\Q$unbalanced\E/x,
        'unbalanced-verbatim diagnostic names the block' );
    return;
}
doxygen_block_command_fixtures();

# --- CRLF catalogs and nested documentation paths ---------------------
# A CRLF checkout is the failure mode a Windows runner without the
# repository .gitattributes rule reproduces.
#
# A nested documentation page is where a native separator leaks into a
# repository-relative comparison.
sub native_locale_path_fixtures {
    my $tmp     = tempdir( CLEANUP => 1 );
    my $android = File::Spec->catdir( $tmp,     'android' );
    my $res     = File::Spec->catdir( $android, 'app', 'src', 'main', 'res' );
    my %dirs    = (
        en      => 'values',
        es      => 'values-es',
        ru      => 'values-ru',
        'zh-CN' => 'values-zh-rCN'
    );
    my %quantities = (
        en      => [qw(one other)],
        es      => [qw(one many other)],
        ru      => [qw(one few many other)],
        'zh-CN' => [qw(other)]
    );
    my %strings = (
        en      => '%1$d items',
        es      => '%1$d elementos',
        ru      => '%1$d элементов',
        'zh-CN' => '%1$d 项'
    );
    my %words = (
        en => { one => 'item',     other => 'items' },
        es => { one => 'elemento', many  => 'elementos', other => 'elementos' },
        ru => {
            one   => 'элемент',
            few   => 'элемента',
            many  => 'элементов',
            other => 'элемента'
        },
        'zh-CN' => { other => '项' }
    );
    for my $tag (qw(en es ru zh-CN)) {
        my $items = join '',
          map { qq{<item quantity="$_">%1\$d $words{$tag}{$_}</item>} }
          @{ $quantities{$tag} };
        my $xml =
            qq{<resources><string name="probe">$strings{$tag}</string>}
          . qq{<plurals name="probe">$items</plurals></resources>};
        write_file( File::Spec->catfile( $res, $dirs{$tag}, 'strings.xml' ),
            $xml );
    }
    write_file(
        File::Spec->catfile( $res, 'xml', 'locales_config.xml' ),
        '<locale-config><locale android:name="en" />'
          . '<locale android:name="es" /><locale android:name="ru" />'
          . '<locale android:name="zh-CN" /></locale-config>'
    );
    write_file(
        File::Spec->catfile( $res, 'values', 'preferences_i2pd_options.xml' ),
        '<resources>'
          . join( '',
            map { qq{<string-array name="$_" translatable="false" />} }
              qw(pref_language_values pref_bandwidth_values pref_loglevel_values)
          )
          . '</resources>'
    );
    write_file(
        File::Spec->catfile(
            $android, 'app', 'src', 'main', 'AndroidManifest.xml'
        ),
        '<manifest android:localeConfig="@xml/locales_config">'
          . '<service android:name="AppLocalesMetadataHolderService" />'
          . '</manifest>'
    );
    write_file(
        File::Spec->catfile( $android, 'app', 'build.gradle' ),
        'androidResources { localeFilters += ["en", "es", "ru", "zh-rCN"] }'
    );
    make_path(
        File::Spec->catdir( $android, 'fastlane', 'metadata', 'android', $_ ) )
      for qw(en-US es-ES ru-RU zh-CN);

    write_theme_resources( $res, \%dirs );
    my $ru_path = File::Spec->catfile( $res, $dirs{ru}, 'strings.xml' );
    my ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 0, 'CRLF fixture baseline is accepted with LF endings' );

    # Byte-exact CRLF: text mode would translate on Windows and hide the
    # very defect under test.
    open my $crlf, '>:raw', $ru_path or die "open $ru_path: $!\n";
    print {$crlf}
      "<resources>\r\n<plurals name=\"probe\">\r\n<item quantity=\"one\">"
      . "%1\$d элемент</item>\r\n<item quantity=\"other\">%1\$d элемента</item>\r\n"
      . "</plurals>\r\n</resources>\r\n";
    close $crlf;
    ( $code, $out ) = run_checker( $locale_checker, '--root', $android );
    is( $code, 1, 'locale checker rejects a CRLF catalog' );
    like(
        $out,
        qr/CRLF[ ]line[ ]ending[ ]in[ ].*strings\.xml:1/x,
        'CRLF diagnostic names the file and line'
    );
    like( $out, qr{\Q$dirs{ru}\E}x, 'CRLF diagnostic names the locale' );
    return;
}
native_locale_path_fixtures();

# --- i18n catalog escape decoding -------------------------------------
# One left-to-right pass keeps a literal backslash-n key, a key with a
# real newline and a key with a backslash followed by a newline as three
# distinct entries.
#
# The previous ordered substitutions decoded the first form into a
# backslash-newline and merged it with the third. This fixture fails on
# that implementation and still rejects a duplicate.
sub native_duplicate_key_fixtures {
    my $tmp                   = tempdir( CLEANUP => 1 );
    my $backslash             = '\\';
    my $escaped_key           = '"probe' . ( $backslash x 2 ) . 'nkey"';
    my $newline_key           = '"probe' . $backslash . 'nkey"';
    my $backslash_newline_key = '"probe' . ( $backslash x 3 ) . 'nkey"';
    my $entries =
        "    { $escaped_key, \"translated\" },\n"
      . "    { $newline_key, \"translated\" },\n"
      . "    { $backslash_newline_key, \"translated\" },\n";

    for my $name (qw(Spanish.cpp Russian.cpp ChineseSimplified.cpp)) {
        write_file( File::Spec->catfile( $tmp, 'i18n', $name ),
            "static const LocaleStrings strings {\n" . $entries . "};\n" );
    }

    # The checker also harvests translatable call sites; an empty
    # source is enough and contributes no keys.
    for my $source (
        'tui/main.cpp',         'libi2pd_client/HTTPProxy.cpp',
        'daemon/Daemon.cpp',    'tools/autoconf_i2pd.cpp',
        'tui/TerminalUnix.cpp', 'tui/TerminalWin32.cpp', 'tui/Commands.h',
        'Win32/Win32App.cpp', 'Win32/DaemonWin32.cpp'
      )
    {
        write_file( File::Spec->catfile( $tmp, split m{/}x, $source ),
            "// no translatable literal\n" );
    }

    my ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
    is( $code, 0, 'i18n checker keeps escaped and newline keys distinct' );
    like( $out, qr/3[ ]keys/x, 'i18n checker counts all three distinct keys' );

    write_file(
        File::Spec->catfile( $tmp, 'i18n', 'Spanish.cpp' ),
        "static const LocaleStrings strings {\n"
          . $entries
          . "    { $escaped_key, \"translated\" },\n" . "};\n"
    );
    ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
    is( $code, 1, 'i18n checker still rejects a duplicate key' );
    like( $out, qr/duplicate[ ]key/x, 'duplicate-key diagnostic is emitted' );
    return;
}
native_duplicate_key_fixtures();

# --- native printf operand contracts ---------------------------------
sub native_printf_operand_fixtures {
    my $tmp = tempdir( CLEANUP => 1 );
    for my $source (
        'tui/main.cpp',         'libi2pd_client/HTTPProxy.cpp',
        'daemon/Daemon.cpp',    'tools/autoconf_i2pd.cpp',
        'tui/TerminalUnix.cpp', 'tui/TerminalWin32.cpp', 'tui/Commands.h',
        'Win32/Win32App.cpp', 'Win32/DaemonWin32.cpp'
      )
    {
        write_file( File::Spec->catfile( $tmp, split m{/}x, $source ),
            "// no translatable literal\n" );
    }
    my $catalog = sub {
        my ( $key, $value, $forms ) = @_;
        my $plural =
          defined $forms
          ? "static const std::map<std::string, std::vector<std::string>> plurals {\n"
          . '    { "%d files", { '
          . $forms
          . " } },\n};\n"
          : '';
        return
            "static const LocaleStrings strings {\n"
          . '    { "'
          . $key . '", "'
          . $value
          . "\" },\n};\n"
          . $plural;
    };
    for my $case (
        [ '%s %d',      '%s %d',      0, 'ordered string and integer' ],
        [ '%s %d',      '%d %s',      1, 'reordered argument types' ],
        [ '%zu',        '%u',         1, 'changed integer length' ],
        [ '%*.*f',      '%*.*f',      0, 'dynamic width and precision' ],
        [ '%*.*f',      '%*f',        1, 'missing precision argument' ],
        [ '%%s %d',     '%%s %d',     0, 'escaped conversion spelling' ],
        [ '%%s %d',     '%s %d',      1, 'escaped percent became an operand' ],
        [ 'Progress %', 'Progreso %', 0, 'literal trailing percent' ],
        [ 'label: ', '标签',        1, 'missing Chinese composition separator' ],
        [ 'label: ', 'метка',     1, 'missing Cyrillic composition separator' ],
        [ '%s',      '%s%n',      1, 'forbidden count write' ],
        [ '%s %d',   '%2$d %1$s', 1, 'nonportable positional operands' ],
        [ '%s',      '%q',        1, 'unsupported conversion' ],
        [ '%s',      '%Ls',       1, 'invalid length and conversion pair' ]
      )
    {
        my ( $key, $translated, $expected, $label ) = @{$case};
        for my $name (qw(Spanish.cpp Russian.cpp ChineseSimplified.cpp)) {
            write_file(
                File::Spec->catfile( $tmp, 'i18n', $name ),
                $catalog->( $key, $name eq 'Spanish.cpp' ? $translated : $key )
            );
        }
        my ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
        is( $code, $expected, "native printf contract: $label" );
        like(
            $out,
            qr/placeholder[ ]mismatch|printf|parity[ ]OK|trailing[ ]space/x,
            'native printf contract emits a relevant diagnostic'
        );
    }
    my %forms = (
        'Spanish.cpp'           => '"%s file", "%d files"',
        'Russian.cpp'           => '"%d file", "%d files", "%d files"',
        'ChineseSimplified.cpp' => '"%d files"'
    );
    for my $name ( sort keys %forms ) {
        write_file(
            File::Spec->catfile( $tmp, 'i18n', $name ),
            $catalog->( 'Status', 'Status', $forms{$name} )
        );
    }
    my ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
    is( $code, 1, 'plural forms preserve their source printf operand types' );
    like(
        $out,
        qr/plural[ ]placeholder[ ]mismatch/x,
        'plural operand diagnostic identifies the contract'
    );

    %forms = (
        'Spanish.cpp'           => '"%d file", "%d files"',
        'Russian.cpp'           => '"%d file", "%d files", "%d files"',
        'ChineseSimplified.cpp' => '"%d files"'
    );
    for my $name ( sort keys %forms ) {
        my $source = $catalog->( 'Status', 'Status', $forms{$name} );
        my $entry  = '    { "%d files", { ' . $forms{$name} . " } },\n";
        $source =~ s/};\n$/$entry};\n/x
          or BAIL_OUT('missing plural fixture boundary');
        write_file( File::Spec->catfile( $tmp, 'i18n', $name ), $source );
    }
    ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
    is( $code, 1, 'duplicate plural keys cannot silently replace forms' );
    like(
        $out,
        qr/duplicate[ ]plural[ ]key/x,
        'duplicate plural diagnostic is explicit'
    );

    # Closed source tables translate labels; protocol/user values do not
    # enter this harvest. Detect every missing source authority.
    for my $fixture (
        [
            'tui/main.cpp',
            'constexpr auto TAB_SHORT_NAMES = { "compact tab probe" };'
        ],
        [
            'tui/main.cpp',
'void App::DrawHelp () { static constexpr auto lines[] = { "  help probe" }; }'
        ],
        [
            'tui/main.cpp',
            'option ("--unchanged-token", "option prose probe");'
        ],
        [ 'tui/TerminalUnix.cpp', 'g_Error = "terminal failure probe";' ],
        [
            'tui/TerminalWin32.cpp',
            'g_Error = "win32 terminal failure probe";'
        ]
      )
    {
        for my $name ( sort keys %forms ) {
            write_file(
                File::Spec->catfile( $tmp, 'i18n', $name ),
                $catalog->( 'Status', 'Status', $forms{$name} )
            );
        }
        write_file( File::Spec->catfile( $tmp, split m{/}x, $fixture->[0] ),
            $fixture->[1] );
        ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
        is( $code, 1, 'trusted source prose requires a native catalog key' );
        like(
            $out,
            qr/missing[ ]source[ ]literal/x,
            'trusted-table harvesting names missing coverage'
        );
        write_file( File::Spec->catfile( $tmp, split m{/}x, $fixture->[0] ),
            "// no translatable literal\n" );
    }
    write_file(
        File::Spec->catfile( $tmp, 'tui', 'main.cpp' ),
        'DrawLine (row, "untrusted rendered data");'
    );
    ( $code, $out ) = run_checker( $i18n_checker, '--root', $tmp );
    is( $code, 0, 'rendered operands remain outside trusted label harvesting' );
    return;
}
native_printf_operand_fixtures();

# --- Unicode Markdown anchors and strict input decoding ---------------
sub markdown_decoding_fixtures {
    my $invalid_encoding = qr/ invalid [ ] (?: UTF-8 | percent [ ] escape ) /x;
    my $decoding_error =
      qr/ $invalid_encoding | NUL [ ] in [ ] local [ ] link /x;
    my $tmp  = tempdir( CLEANUP => 1 );
    my $docs = File::Spec->catdir( $tmp, 'docs' );
    my $page = File::Spec->catfile( $docs, 'page.md' );

    # Explicit UTF-8 bytes keep this raw fixture writer platform-neutral.
    my $emdash = "\xE2\x80\x94";
    my $upper  = "\xD0\x9F\xD0\xA0\xD0\x98\xD0\x92\xD0\x95\xD0\xA2";
    my $lower  = "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";
    write_file( $page, "# RT-087 $emdash Armed probe\n\n# $upper\n" );
    write_file( File::Spec->catfile( $docs, 'index.md' ),
        "[probe](page.md#rt-087-armed-probe)\n[cyrillic](page.md#$lower)\n" );
    my ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 0, 'Unicode headings and link fragments share decoded text' );
    my $escaped = join '', map { sprintf '%%%02X', $_ } unpack 'C*', $lower;
    write_file( File::Spec->catfile( $docs, "$lower.md" ),  "# $upper\n" );
    write_file( File::Spec->catfile( $docs, "$lower.png" ), '' );
    write_file(
        File::Spec->catfile( $docs, 'index.md' ),
        "[encoded]("
          . $escaped . ".md#"
          . $escaped . ")\n"
          . "![image]("
          . $escaped
          . ".png)\n"
          . "<img src=\""
          . $escaped
          . ".png\">\n"
    );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 0, 'escaped UTF-8 paths, fragments and images resolve' );

    # Parent paths and fixture contents remain raw UTF-8 bytes. A decoded
    # filename must not upgrade the already encoded parent a second time.
    my $nested = File::Spec->catdir( $docs, $lower );
    write_file( File::Spec->catfile( $nested, "$lower.md" ),  "# $upper\n" );
    write_file( File::Spec->catfile( $nested, "$lower.png" ), '' );
    write_file(
        File::Spec->catfile( $nested, 'index.md' ),
        "[encoded]($escaped.md#$escaped)\n"
          . "[literal]($lower.md#$lower)\n"
          . "![image]($escaped.png)\n<img src=\"$escaped.png\">\n"
    );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 0, 'Unicode parent paths preserve encoded filename bytes' );
    ( $code, $out ) = run_checker( $link_checker, $nested );
    is( $code, 0, 'Unicode documentation root resolves relative links' );

    write_file(
        File::Spec->catfile( $docs, 'index.md' ),
        "[broken](page.md#$lower-missing)\n"
    );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 1, 'valid Unicode missing fragment keeps link-failure status' );
    like( $out, qr/\Q$lower\E-missing/x,
        'missing fragment diagnostic renders UTF-8 bytes' );
    unlike(
        $out,
        qr/Wide[ ]character/x,
        'Unicode diagnostics do not emit Perl encoding warnings'
    );

    for my $component ( 'page.md#%C3%28', '%C3%28.md', '%00.md', '%GG.md' ) {
        write_file( File::Spec->catfile( $docs, 'index.md' ),
            "[invalid]($component)\n" );
        ( $code, $out ) = run_checker( $link_checker, $docs );
        is( $code, 1, 'malformed local URL component is rejected' );
        like( $out, $decoding_error,
            'component decoding fails with a non-content diagnostic' );
    }
    write_file( File::Spec->catfile( $docs, 'index.md' ), "[page](page.md)\n" );
    write_file( $page, "# Invalid \xC3\x28\n" );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    isnt( $code, 0, 'malformed UTF-8 heading input is rejected' );
    like(
        $out,
        qr/invalid[ ]UTF-8[ ]in[ ]Markdown[ ]file/x,
        'malformed Markdown has an explicit encoding diagnostic'
    );
    write_file( $page, "# Present\n" );
    write_file(
        File::Spec->catfile( $docs, 'index.md' ),
        "[invalid](page.md#\xC3\x28)\n"
    );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    isnt( $code, 0, 'malformed UTF-8 link input is rejected' );
    like(
        $out,
        qr/invalid[ ]UTF-8[ ]in[ ]Markdown[ ]file/x,
        'link parsing uses the same strict decoder as anchor parsing'
    );
    return;
}
markdown_decoding_fixtures();

# --- nested documentation pages --------------------------------------
sub nested_documentation_link_fixtures {
    my $tmp  = tempdir( CLEANUP => 1 );
    my $docs = File::Spec->catdir( $tmp, 'docs' );
    write_file(
        File::Spec->catfile( $docs, 'index.md' ),
        "# Home\n\n[nested](sub/page.md)\n"
    );
    write_file( File::Spec->catfile( $docs, 'sub', 'page.md' ),
        "# Page\n\n[home](../index.md)\n" );
    write_file(
        File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n  - Page: sub/page.md\n"
    );

    my ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 0, 'doc link checker resolves nested and parent links' );

    # Three levels up leaves the repository root, which is the parent of
    # the documentation directory.
    write_file(
        File::Spec->catfile( $docs, 'sub', 'page.md' ),
        "# Page\n\n[out](../../../outside.md)\n"
    );
    ( $code, $out ) = run_checker( $link_checker, $docs );
    is( $code, 1, 'doc link checker rejects a target above the repository' );
    like(
        $out,
        qr/\(escapes[ ]repository\)/x,
        'escape diagnostic is emitted for a parent-of-repository link'
    );

    for my $target ( 'missing/deep.md', 'missing/../page.md',
        '../index.md/../index.md' )
    {
        write_file( File::Spec->catfile( $docs, 'sub', 'page.md' ),
            "# Page\n\n[missing]($target)\n" );
        ( $code, $out ) = run_checker( $link_checker, $docs );
        is( $code, 1,
            'untraversable or missing contained target stays invalid' );
        unlike(
            $out,
            qr/\(escapes[ ]repository\)/x,
            'contained missing suffix is not classified as a repository escape'
        );
    }

    my $outside = File::Spec->rel2abs( tempdir( CLEANUP => 1 ) );
    write_file( File::Spec->catfile( $outside, 'present.md' ), "# Outside\n" );
    my $jump        = File::Spec->catfile( $docs, 'sub', 'jump' );
    my $linked      = eval { symlink( $outside, $jump ) };
    my $link_reason = $@ || "$!";
    $linked &&= -l $jump && defined( readlink($jump) );
    BAIL_OUT('cannot create genuine symlink fixture')
      if !$linked && $^O ne 'MSWin32';
  SKIP: {
        skip "native symlink unavailable: $link_reason", 8 unless $linked;

        # Use the checker's supported inline grammar. This control proves
        # that the physical escape is recognized before missing suffixes.
        write_file(
            File::Spec->catfile( $docs, 'sub', 'page.md' ),
            "# Page\n\n[out](jump/present.md)\n"
        );
        ( $code, $out ) = run_checker( $link_checker, $docs );
        is( $code, 1, 'existing physical symlink target escapes repository' );
        like(
            $out,
            qr/\(escapes[ ]repository\)/x,
            'supported inline link reaches the containment checker'
        );
        for my $target ( 'jump/missing.md', 'jump/missing/../leaf.md',
            'jump/../leaf.md' )
        {
            write_file( File::Spec->catfile( $docs, 'sub', 'page.md' ),
                "# Page\n\n[out]($target)\n" );
            ( $code, $out ) = run_checker( $link_checker, $docs );
            is( $code, 1,
                'physical symlink prefix cannot escape through a missing target'
            );
            like(
                $out,
                qr/\(escapes[ ]repository\)/x,
'missing-target containment follows symlinks before parent components'
            );
        }
    }
    return;
}
nested_documentation_link_fixtures();

# --- nested navigation pages -----------------------------------------
sub nested_documentation_navigation_fixtures {
    my $tmp  = tempdir( CLEANUP => 1 );
    my $docs = File::Spec->catdir( $tmp, 'docs' );
    write_file( File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n" );
    write_file( File::Spec->catfile( $docs, 'index.md' ), "# Home\n" );
    write_file( File::Spec->catfile( $docs, 'sub', 'page.md' ),  "# Nested\n" );
    write_file( File::Spec->catfile( $docs, 'img', 'logo.png' ), '' );
    write_file( File::Spec->catfile( $docs, 'img', 'favicon.ico' ), '' );
    write_file( File::Spec->catfile( $docs, 'stylesheets', 'brand.css' ), '' );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'logo-horizontal-light.svg'
        ),
        ''
    );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'github', 'banner.svg'
        ),
        ''
    );
    write_file(
        File::Spec->catfile(
            $docs, 'assets', 'branding', 'github', 'social-preview.svg'
        ),
        ''
    );

    my ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 1, 'doc navigation checker rejects an unlisted nested page' );
    like(
        $out,
        qr{unlisted[ ]Markdown:[ ]sub/page\.md}x,
        'nested page is reported with / separators'
    );

    write_file(
        File::Spec->catfile( $docs, 'mkdocs.yml' ),
        "nav:\n  - Home: index.md\n  - Nested: sub/page.md\n"
    );
    ( $code, $out ) = run_checker( $nav_checker, $tmp );
    is( $code, 0, 'doc navigation checker accepts a listed nested page' );
    return;
}
nested_documentation_navigation_fixtures();

# --- check-vectors unexpected pass exit status ------------------------
SKIP: {
    skip 'the temporary executable harness uses POSIX shebang execution', 6
      if $^O eq 'MSWin32';
    local $ENV{OPENI2PD_VECTOR_FIXTURE_SIGNAL} = 0;
    my $tmp     = tempdir( CLEANUP => 1 );
    my $vectors = File::Spec->catdir( $tmp, 'vectors' );
    my $input   = "SAM fixture\n";
    my $case_id = 'sam-unexpected-pass';
    my $case    = File::Spec->catfile( $vectors, "$case_id.case.json" );
    my $payload = File::Spec->catfile( $vectors, 'input.txt' );
    my $harness = File::Spec->catfile( $tmp,     'vector-harness.pl' );
    my $vector_checker =
      File::Spec->catfile( $root, 'tests', 'interop', 'check-vectors.pl' );

    write_file( $payload, $input );
    write_file(
        $case,
        JSON::PP->new->canonical->encode(
            {
                id          => $case_id,
                kind        => 'sam',
                input       => 'input.txt',
                format      => 'raw',
                sha256      => sha256_hex($input),
                expectation => 'accept',
                expect      => { status => 'accepted' },
                provenance  => {
                    java => [
                        {
                            path     => 'Fixture.java',
                            line     => 1,
                            contains => 'fixture'
                        }
                    ],
                    spec => ['fixture']
                },
                known_gap => 'intentional regression fixture'
            }
          )
          . "\n"
    );
    copy(
        File::Spec->catfile(
            $root, 'tools', 'tests', 'fixtures', 'vector-status-stub.pl'
        ),
        $harness
    ) or BAIL_OUT("copy vector status fixture: $!");
    chmod 0700, $harness or die "chmod $harness: $!\n";

    my ( $code, $out, $kind ) =
      run_checker( $vector_checker, '--vectors', $vectors, '--binary',
        $harness );
    is( $code, 1, 'vector checker fails when a known gap unexpectedly passes' );
    is( $kind, 'exit', 'unexpected pass is a normal checker failure' );
    like(
        $out,
        qr/UNEXPECTED-PASS[ ]\Q$case_id\E/x,
        'unexpected pass diagnostic names the fixture'
    );

    my $normal_case = JSON::PP->new->decode( read_fixture_file($case) );
    delete $normal_case->{known_gap};
    write_file( $case, JSON::PP->new->canonical->encode($normal_case) . "\n" );
    {
        local $ENV{OPENI2PD_VECTOR_FIXTURE_SIGNAL} = 1;
        ( $code, $out, $kind ) =
          run_checker( $vector_checker, '--vectors', $vectors, '--binary',
            $harness );
        is( $code, 1, 'valid JSON cannot hide a signal-terminated harness' );
        is( $kind, 'exit', 'checker reports the child failure normally' );
        like(
            $out,
            qr/harness[ ]terminated[ ]by[ ]signal[ ][0-9]+/x,
            'checker retains the POSIX terminal cause'
        );
    }
}

# --- check-vectors decoded fixture input ------------------------------
SKIP: {
    skip 'the temporary executable harness uses POSIX shebang execution', 3
      if $^O eq 'MSWin32';
    my $tmp     = tempdir( CLEANUP => 1 );
    my $vectors = File::Spec->catdir( $tmp, 'vectors' );
    my $case_id = 'i2cp-hex-decoded';
    my $case    = File::Spec->catfile( $vectors, "$case_id.case.json" );
    my $payload = File::Spec->catfile( $vectors, 'input.hex' );
    my $harness = File::Spec->catfile( $tmp,     'vector-harness.pl' );
    my $vector_checker =
      File::Spec->catfile( $root, 'tests', 'interop', 'check-vectors.pl' );

    write_file( $payload, "# decoded fixture bytes\n0000 0000 01\n" );
    write_file(
        $case,
        JSON::PP->new->canonical->encode(
            {
                id          => $case_id,
                kind        => 'i2cp',
                input       => 'input.hex',
                format      => 'hex',
                sha256      => sha256_hex( pack 'H*', '0000000001' ),
                expectation => 'accept',
                expect      => {
                    ok    => JSON::PP::true,
                    value => { raw => '0000000001' }
                },
                provenance => {
                    java => [
                        {
                            path     => 'Fixture.java',
                            line     => 1,
                            contains => 'fixture'
                        }
                    ],
                    spec => ['fixture']
                }
            }
          )
          . "\n"
    );
    copy(
        File::Spec->catfile(
            $root, 'tools', 'tests', 'fixtures', 'vector-status-stub.pl'
        ),
        $harness
    ) or BAIL_OUT("copy vector echo fixture: $!");
    chmod 0700, $harness or die "chmod $harness: $!\n";

    local $ENV{OPENI2PD_VECTOR_FIXTURE_ECHO} = 1;
    my ( $code, $out, $kind ) =
      run_checker( $vector_checker, '--vectors', $vectors, '--binary',
        $harness );
    is( $code, 0,
        'vector checker decodes hex fixtures before invoking the harness' );
    is( $kind, 'exit', 'decoded fixture run exits normally' );
    like(
        $out,
        qr/PASS[ ]\Q$case_id\E/x,
        'decoded fixture case passes with the exact wire bytes'
    );
}

# --- child wait status decoding --------------------------------------
sub child_wait_status_fixtures {
    for my $exit_code ( 0, 1, 2, 127, 255 ) {
        my ( $code, $kind, $detail ) =
          decode_wait_status( 17, 17, $exit_code << 8, 0 );
        is( $code,   $exit_code, 'shifted child exit code is portable' );
        is( $kind,   'exit',     'normal exit needs no platform POSIX macro' );
        is( $detail, 0,          'normal exit has no signal or errno' );
    }
    my ( $wrong_code, $wrong_kind ) = decode_wait_status( 17, 18, 0, 0 );
    is( $wrong_code, 255, 'an unrelated reaped child cannot report success' );
    is( $wrong_kind, 'waitpid-error', 'child identity mismatch is distinct' );
    my ( $invalid_code, $invalid_kind ) = decode_wait_status( 17, 17, -1, 0 );
    is( $invalid_code, 255, 'invalid child status never reports success' );
    is( $invalid_kind, 'waitpid-error', 'invalid status remains a wait error' );
    my ($abnormal_code) = decode_wait_status( 17, 17, 127, 0 );
    is( $abnormal_code, 255,
        'stopped or abnormal status never reports success' );
    my ( $code, $kind, $detail ) = decode_wait_status( 17, -1, 0, ECHILD );
    is( $code,   255,             'waitpid failure maps to a non-zero status' );
    is( $kind,   'waitpid-error', 'waitpid failure has its own status kind' );
    is( $detail, ECHILD,          'waitpid failure retains the errno value' );

  SKIP: {
        skip 'Perl signal termination status is not portable to Win32', 3
          if $^O eq 'MSWin32';
        my $tmp          = tempdir( CLEANUP => 1 );
        my $signal_child = File::Spec->catfile( $tmp, 'signal-child.pl' );
        copy(
            File::Spec->catfile(
                $root, 'tools', 'tests', 'fixtures', 'signal-child.pl'
            ),
            $signal_child
        ) or BAIL_OUT("copy signal child fixture: $!");
        chmod 0700, $signal_child or BAIL_OUT("chmod signal child fixture: $!");
        my ( $signal_code, $out, $signal_kind, $signal ) =
          run_checker($signal_child);
        isnt( $signal_code, 0,
            'signal-terminated child is not reported as successful' );
        is( $signal_kind, 'signal',
            'run_checker distinguishes signal termination' );
        cmp_ok( $signal, '>', 0, 'signal number is retained for diagnostics' );
    }
    return;
}
child_wait_status_fixtures();

done_testing();

=head1 NAME

maintenance-checkers.t - negative fixtures for the static maintenance checks

=head1 SYNOPSIS

    prove -v tools/tests/maintenance-checkers.t

=head1 DESCRIPTION

Test::More suite that proves the static checkers still detect the defects they
exist for. Every fixture is written into a private File::Temp tree, so the
repository is never modified and the assertions do not depend on the current
documentation, Android or JNI state.

Covered checks:

=over 4

=item *

F<tools/scripts/check-doc-links.pl> must reject a relative link to a missing
page (exit 1 plus the expected diagnostic) and accept the tree once the
target exists; a nested page's parent link must resolve and a link that
leaves the repository root must be reported as escaping it;

=item *

F<tools/scripts/check-doc-nav.pl> must reject a Markdown page that is not in
the navigation and accept it after it is listed, including a page in a
nested directory (reported with C</> separators on every platform). It
counts allowlisted pages outside navigation and reports HTML separately;

=item *

F<android/tools/check-android-locales.pl> must reject CRLF line endings,
wrong plural categories, untranslated English fallbacks, ASCII numeric
range hyphens, placeholder drift and string-array item count drift, naming
the offending locale and resource;

=item *

F<android/tools/check-android-javadoc.pl> must reject a raw
angle-bracket placeholder, an unregistered C<@implNote> tag and a
documented parameter the declaration does not have, and must accept the
same placeholder inside C<{@code}>.

=item *

F<android/tools/check-android-jni-symbols.pl> must accept matching
declarations, reject a Java native method without a C++ definition, and
reject a C++ definition without a Java declaration.

=item *

F<tools/scripts/check-doxygen-params.pl> must reject a documented function
that leaves a parameter out, a parameter documented twice in one block, and a
C<.cpp> definition that repeats the C<@param> block its header declaration
already carries; it must accept a block with no C<@param>, a definition that
owns the parameter contract, and a same-named local helper with a different
parameter count.

=item *

F<i18n/check-i18n-catalogs.pl> must decode C++ escapes in one pass: a literal
backslash-n key, a real-newline key and a backslash-newline key stay distinct
entries (the previous ordered substitutions merged two of them), and a genuine
duplicate key is still rejected.

=item *

F<tools/scripts/check-workflows.pl> must reject block-scalar and
C<github.event.inputs> interpolation, inline write permissions, continued
publication commands, missing document/concurrency/timeout/shell metadata and
unresolved security review refs. The security resolver fixture exercises full
SHA and short ref resolution plus malformed, unresolved and ambiguous refusal.
Supervision fixtures change the caller, environment, SHA comparison,
attempt, step list, job conditions and individual dependencies. A new
job without a supervisor dependency must also fail the check. When POSIX
Bash is available, a synthetic environment exercises the accepted review
script and verifies that refusals produce no attempt output. Windows
fixtures alter individual checkout guards, the MSVC rebuild target
selection, staging order and the manual artifact identity. They do
not execute a workflow or access GitHub.

=item *

F<tests/interop/check-vectors.pl> must return failure when a differential
case marked C<known_gap> unexpectedly matches its expected value. A temporary
SAM fixture and harness isolate this exit-status contract from the checked-in
vector corpus.

=item *

C<run_checker> must distinguish normal exit, signal termination and
C<waitpid> failure. The suite uses a signal-terminated Perl child and a
synthetic C<ECHILD> decoder input to pin both non-normal paths.

=back

=head1 OUTPUT AND EXIT STATUS

TAP on STDOUT; the process exits non-zero when an assertion fails. Each
checker runs as a child Perl process, and its status and combined
STDOUT/STDERR are captured by C<run_checker>. Normal exits retain their exit
code; signal termination is reported as C<128 + signal>, and wait failures
return 255 with a distinct status kind and errno detail. Interrupted waits
retry on C<EINTR>.

The child's STDERR is merged into the captured STDOUT stream, because the
diagnostics under test are written to STDERR while the summaries go to
STDOUT, and Win32 C<select()> only accepts sockets: draining two pipes with
C<IO::Select> silently returned an empty capture on Windows and reported
every diagnostic assertion as missing.

=head1 DEPENDENCIES

Core Perl with Test::More, File::Temp, File::Path, File::Spec, File::Basename,
File::Copy, File::Find, FindBin and IPC::Open3. No compiler, build or network
access is used; the only
executed programs are the checkers under test.

=head1 PORTABILITY

Uses C<fork>-based C<open3> and POSIX wait semantics through IPC::Open3 and
C<waitpid>, which the OpenBSD base interpreter provides. The capture is a
single stream so no readiness wait on a pipe is needed; a checker that never
exits is bounded by the CTest timeout of this suite. The fixture trees are
removed through C<CLEANUP> even when an assertion fails.
