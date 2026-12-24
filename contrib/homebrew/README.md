<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Homebrew formula.

Documents the Linux-only Homebrew formula, tap mirroring and update procedure.
-->

# Homebrew formula

`contrib/homebrew/Formula/openi2pd.rb` is a Linux-only Homebrew formula for
openi2pd. It builds the router with its native ncursesw TUI, BitTorrent client
and auxiliary tools from the published release source asset.

## Platform support

Upstream CMake accepts Linux, OpenBSD, Windows and Android only and rejects
macOS in `build/CMakeLists.txt`. Consequently the formula declares
`depends_on :linux`; macOS on Apple Silicon and Intel is unsupported until a
native macOS port exists. There are no macOS bottles and macOS installation is
not claimed or validated. On macOS use the upstream `i2pd` formula instead
(`brew install i2pd`).

The formula conflicts with the upstream `i2pd` formula because both install
the `i2pd` binary and configuration paths.

## Install from a tap

Homebrew requires a tap repository to expose a non-core formula. The public
tap is <https://github.com/daviduhden/homebrew-openi2pd> with the usual layout:

```text
Formula/openi2pd.rb
```

Copy `contrib/homebrew/Formula/openi2pd.rb` into the tap repository and keep
the tap copy in sync with this repository. The formula is source-built and
declares `deny_network_access!` for reproducible offline builds; no dependency
is downloaded by the build.

Example commands on Linux:

```sh
brew tap daviduhden/openi2pd
brew install daviduhden/openi2pd/openi2pd
```

Use the full tap-qualified name because the formula name `openi2pd` differs
from the upstream `i2pd` formula. Optionally inspect the tap formula before
installing:

```sh
brew audit --strict daviduhden/openi2pd/openi2pd
brew test daviduhden/openi2pd/openi2pd
```

The manual `brew audit`, `brew style` and `brew test` runs are validation
steps for the external tap; they are not claimed by this repository's static
checks.

## What is installed

- Binaries: `i2pd`, `i2pd-tui`, `i2pdctl`, and the auxiliary tools from
  `I2PD_BUILD_TOOLS=ON` (including `keygen`, `keyinfo`, `i2pbase64`,
  `famtool`, `routerinfo` and `verifyhost`).
- Manual pages under Homebrew's `share/man/man1`.
- Certificates under `opt_prefix/share/i2pd/certificates`.
- Selected documentation and notices under Homebrew's `doc` directory,
  including `LICENSE`, `NOTICE`, `LICENSE.docs`, `LICENSE.i2pd-tools` and
  `README.i2pd-tools`.
- Sample configuration and tunnel examples under `pkgshare`.

`i2pdctl` is installed in `libexec` and exposed through a wrapper in `bin`
that adds `openssl@4`'s `opt_bin` to `PATH` for the shell-free `openssl
s_client` fallback. The installed script still uses only core Perl modules and
an optional `IO::Socket::SSL`.

### Persistent paths

The default configuration is copied from `pkgshare` to `etc/i2pd` by
`post_install_steps` only when the target file is absent. Existing operator
configuration is preserved on upgrade. The service keeps persistent data,
logs and the pid file outside the Cellar:

```text
etc/i2pd/i2pd.conf
etc/i2pd/subscriptions.txt
etc/i2pd/tunnels.conf
etc/i2pd/tunnels.conf.d/
var/lib/i2pd/
var/log/i2pd/i2pd.log
var/run/i2pd/i2pd.pid
```

The `var` directories are created with mode `0700`.

## Service behavior and limitations

`brew services start openi2pd` starts `i2pd` in the foreground with explicit
configuration, tunnel, certificate, data and pid paths:

```text
i2pd --conf=.../etc/i2pd/i2pd.conf \
     --tunconf=.../etc/i2pd/tunnels.conf \
     --tunnelsdir=.../etc/i2pd/tunnels.conf.d \
     --certsdir=.../opt/openi2pd/share/i2pd/certificates \
     --datadir=.../var/lib/i2pd \
     --pidfile=.../var/run/i2pd/i2pd.pid \
     --service --foreground
```

`brew services` generates a user systemd unit; it is not the packaged system
unit. In particular:

- It runs under the installing user, not a dedicated `i2pd` account, and does
  not install sysusers/tmpfiles policy.
- It does not apply `User=i2pd`, `KillMode=mixed`, `KillSignal=SIGINT` or the
  packaged SELinux/AppArmor policy. The service stanza sets `stop_timeout` to
  660 seconds, but the full 600-second SIGINT drain of a packaged service is
  not guaranteed through `brew services stop`.
- Run the service as a normal user, not with `sudo`. Data, log and run
  directories are created under Homebrew's `var` prefix for that user.
- Logs are redirected to `var/log/i2pd/i2pd.log`. `privsep.log` requires
  `log = file` or `log = syslog` and a configured worker account/policy;
  the default stdout destination cannot use the isolated log worker.
- Custom configuration paths, additional tunnel files and certificate updates
  are operator-managed under `etc/i2pd` and `var`.

## Updating the formula for a release

A new release requires the published source asset URL and its verified
SHA-256 from the GitHub Release. Do not invent a checksum. Update packaging
metadata in both this checkout and the tap copy with the maintained updater:

```sh
perl tools/scripts/update-packaging-metadata.pl --write \
  --version X.Y.Z \
  --source-sha256 <64-hex-sha256> \
  --changelog-date "Day Mon DD YYYY" \
  --tap-formula /path/to/homebrew-openi2pd/Formula/openi2pd.rb
```

Then inspect the diff and verify consistency:

```sh
perl tools/scripts/update-packaging-metadata.pl --check \
  --tap-formula /path/to/homebrew-openi2pd/Formula/openi2pd.rb
```

The updater synchronizes `libi2pd/version.h`, RPM spec versions, source URLs
and changelog entries, `contrib/rpm/source.sha256`, the Homebrew formula and
optional tap formula, the OpenBSD port tag, the four canonical manual pages
and `tools/scripts/i2pdctl`. It validates every target before atomic writes
and preserves existing file permissions. It reports mismatches for the static
RPM template, Debian changelog and Android version fields, but does not rewrite
those release-managed surfaces or historical release documentation.

Before publishing a tap update, also confirm on Linux that the resulting
formula passes the tap's manual `brew audit --strict` and `brew test` checks.
No Homebrew bottle is built or claimed by this repository.
