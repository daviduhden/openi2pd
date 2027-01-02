<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/HOMEBREW.

Documents the Linux-only Homebrew/Linuxbrew formula and tap for OpenI2Pd.

-->

# Homebrew on Linux

The Homebrew tap for OpenI2Pd is
<https://github.com/daviduhden/homebrew-openi2pd>. The formula is
**Linux-only** and is intended for Homebrew on Linux (Linuxbrew), including
the standard `/home/linuxbrew/.linuxbrew` prefix and x86_64/arm64 Linux hosts.

Check the version in the tap with `brew info daviduhden/openi2pd/openi2pd`
before upgrading. The [4.3.1 release](../releases/4.3.1.md) is the latest
published release. The checked-in project formula uses the verified 4.3.1
source archive; post-publication Homebrew validation run `53302644514` on
commit `942358557` passed both Linux architectures. The synchronized tap
commit `4337827` uses the same formula and passed its manual formula run
`53302665808` on both architectures. For the historical 4.3.0 release,
post-publication formula validation passed on both Linux architectures. No
prebuilt bottles are published.
The Linux formula builds from source. See the [packaging overview](README.md),
[compatibility matrix](COMPATIBILITY.md),
[reproducibility notes](REPRODUCIBILITY.md) and
[init systems](INIT-SYSTEMS.md).

## Install and upgrade

Install the tap and formula as the normal user, never with `sudo`:

```sh
brew tap daviduhden/openi2pd
brew install daviduhden/openi2pd/openi2pd
```

The fully qualified install form works without a separate tap command and
taps the repository as needed:

```sh
brew install daviduhden/openi2pd/openi2pd
```

The
[`contrib/homebrew/Formula/openi2pd.rb`](https://github.com/daviduhden/openi2pd/blob/main/contrib/homebrew/Formula/openi2pd.rb)
formula uses `openi2pd-4.3.1-source.tar.gz` with SHA-256
`3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`.
The checked-in formula carries this verified 4.3.1 pin from the
post-publication metadata update. It requires `:linux` and has no
macOS support. Until bottles are published, a normal install builds from
source; to force that path explicitly use
`brew install --build-from-source daviduhden/openi2pd/openi2pd`.

```sh
brew update
brew upgrade openi2pd
brew list --versions openi2pd
```

The formula installs the router, TUI and tools in the Homebrew prefix. It
does not replace the Debian/RPM packaging and does not add Java, Python or
GNU Make dependencies. CMake and Ninja perform the C++23 source build; the
runtime `i2pdctl` script needs Perl and its core modules.

## macOS is not supported

The tap formula uses `depends_on :linux`. There are no macOS bottles.
On macOS, `brew install i2pd` selects the separate PurpleI2P project.
The [experimental Darwin source build](MACOS.md) does not change the
tap's platform policy.

## Dependencies and layout

The Linux Homebrew formula uses Homebrew-provided build and runtime
dependencies: `cmake`, `ninja`, `boost` (including the compiled JSON and URL
libraries), `openssl@4`, `miniupnpc`, `ncurses`, `zlib-ng-compat` and `perl`
for `i2pdctl`. Homebrew Linux provides the zlib compatibility interface
through `zlib-ng-compat` (Boost also links it), so declaring plain `zlib`
causes a linkage mismatch; the formula passes the `zlib-ng-compat` prefix to
CMake. The build is a normal CMake/Ninja source build; GNU Make, Java and
Python are not required.

Mutable paths stay under the Homebrew prefix rather than inside the versioned
Cellar:

| Path | Contents |
|---|---|
| `$(brew --prefix)/etc/i2pd` | Sample configuration (`i2pd.conf`, `tunnels.conf`, `subscriptions.txt` and tunnel fragments) |
| `$(brew --prefix)/var/lib/i2pd` | Router keys, netDb, peer profiles, torrent state and local TUI socket |
| `$(brew --prefix)/var/run/i2pd` | Router PID file (mode `0700` directory) |
| `$(brew --prefix)/var/log/i2pd/i2pd.log` | Service stdout/stderr log captured by `brew services` |
| `$(brew --prefix)/bin` | Linked `i2pd`, `i2pd-tui`, auxiliary tools and wrapped `i2pdctl` |
| `opt_prefix/share/i2pd/certificates` | Read-only packaged certificates; the formula passes this canonical i2pd path explicitly |

Read-only certificates are taken from the formula's
`opt_prefix/share/i2pd/certificates` location, and the service passes the prefix
configuration, tunnel, data, PID and certificate paths explicitly. The
formula copies the packaged sample configuration into `etc/i2pd` in its
`post_install_steps` block only when the corresponding file is absent. Upgrades and
reinstalls preserve existing configuration; remove a file deliberately before
reinstalling if you want to regenerate the packaged sample. Keep the
configuration and data directories private to your account; do not make the
data directory world-readable or expose keys/logs. The local TUI socket is
mode `0600` and peer-checked by the router.

## Running as a user service

Homebrew's services integration manages the router as the logged-in user.
Use the formula name with `brew services`:

```sh
brew services start openi2pd
brew services info openi2pd
brew services restart openi2pd
brew services stop openi2pd
```

Do not run these commands with `sudo`. On Linux, `brew services` manages a
normal user systemd unit under the installing user, not a system service
account. Homebrew does not install the packaged hardening unit, the
`User=i2pd`/`KillMode=mixed`/`KillSignal=SIGINT` settings, the `sysusers.d` or
`tmpfiles.d` snippets, or SELinux/AppArmor policy. There is no `i2pd` system
user created by this formula and no systemd system unit from the package set.
If you need system-wide service hardening, use the Debian or Fedora package
definitions instead.

`brew services stop openi2pd` does not carry the packaged systemd unit's
`KillSignal=SIGINT` and `KillMode=mixed` settings. The formula's user unit
has a 660-second stop timeout, but stopping through `brew services stop` uses
the user unit's default stop behavior (normally `SIGTERM`) rather than the
guaranteed `SIGINT` transit-drain path. Plan restarts and upgrades accordingly
and do not assume a full 600-second tunnel drain occurred after the command
returns.

Run `i2pd-tui` as the same logged-in user that owns the service and pass the
prefix data directory so it resolves the local socket under the Homebrew
prefix:

```sh
i2pd-tui --conf="$(brew --prefix)/etc/i2pd/i2pd.conf" \
  --datadir="$(brew --prefix)/var/lib/i2pd"
```

The TUI is an interactive client, not a service.

## Configuration, logging and privilege separation

Configure the router through `$(brew --prefix)/etc/i2pd/i2pd.conf` and the
other files under `etc/i2pd`; `--conf`, `--datadir` and related options should
point at the prefix paths when invoking the daemon manually. The packaged
`etc/i2pd/subscriptions.txt` is a sample; the daemon's live subscription
path is under the data directory (`DataDirPath`/`addressbook.subscriptions`),
so point the configuration at the sample explicitly if you want to use it.
The formula's
`brew services` definition captures the service's stdout and stderr in
`$(brew --prefix)/var/log/i2pd/i2pd.log`; the packaged sample configuration
still uses the normal stdout logging by default. If you switch to
`log = file`, set `logfile` to a private path such as
`$(brew --prefix)/var/log/i2pd/i2pd.log`. Keep log output free of
credentials, keys and private identity material.

If you enable privilege-separation logging (`privsep.enabled` with
`privsep.log`), the configured sink must be `log = file` or
`log = syslog`; the default stdout sink used by this service cannot use the
isolated log worker because isolated worker stdio is `/dev/null` and there
is no weaker fallback. On Homebrew, the natural choices are a private file
under `$(brew --prefix)/var/log/i2pd` or the system syslog service. Homebrew
does not install a logrotate configuration; if using a file log, arrange
rotation with `copytruncate` or archive while stopped and check permissions
after rotation. User-level isolation also needs a configured worker account
and policy that Homebrew does not provision. The default router still has
the core's legacy network and persistent-write authority; see
[privilege separation](../security/privilege-separation.md) for what the
optional workers do and do not isolate.

## Conflicts with the core i2pd formula

The Homebrew core formula named `i2pd` is upstream PurpleI2P. `openi2pd` and
upstream i2pd both provide the `i2pd` executable and related paths, so install
one of them, not both. The tap's package artwork derives from the canonical
`assets/branding/symbol.svg` and follows the
[brand guidelines](../design/BRAND-GUIDELINES.md). Check the currently installed formulas before
switching:

```sh
brew list --versions i2pd openi2pd
brew info openi2pd
```

Uninstall the other formula and stop its service before installing this tap,
and back up router keys and data before switching. Never install a bottle or
formula from one project over the other's existing data directory without a
verified backup and the [upgrade checklist](../user-guide/install.md).

## Bottles and formula updates

A manual-only GitHub Actions workflow is prepared to build Linux x86_64 and
arm64 bottles for the tap. There are no automatic `push`, `pull_request` or
`schedule` triggers, no automatic tap pushes, and no published or validated
bottles yet. The historical `79cf34a95` validation did not build bottles;
bottle builds remain optional evidence. Until a manual bottle run passes and
bottles are published, installation builds from source as shown above.

Formula and packaging metadata updates are maintained with
[`tools/scripts/update-packaging-metadata.pl`](https://github.com/daviduhden/openi2pd/blob/main/tools/scripts/update-packaging-metadata.pl)
and a manual workflow. The workflow checks the installed tap copy using
`--tap-formula "$HOMEBREW_TAP_DIR/Formula/openi2pd.rb"` and requires the
canonical `etc/i2pd`, `share/i2pd` and `var/lib/i2pd` paths; noncanonical
`openi2pd` path spellings are rejected. Do not edit generated metadata by
hand in a way that bypasses the maintained script, and do not add automatic
update or publication triggers.

## Troubleshooting

### Compiler floor

The project requires C++23 with GCC 13+ or Clang 17+. Check the compiler that
Homebrew selects before building:

```sh
c++ --version
brew --prefix
```

If the host compiler is older, install a supported brew-provided GCC or LLVM
toolchain and point the build at it (for example through `HOMEBREW_CC` and
`HOMEBREW_CXX` or CMake's compiler selection), while keeping Homebrew's
compiler choices consistent. CMake 3.24+ and Ninja from Homebrew are also
required. Do not lower the language level or try to build with GNU Make
instead of CMake/Ninja; the build graph is CMake-only.

### OpenSSL prefix and keg-only paths

The formula uses `openssl@4`, which may be keg-only or installed in a
non-default prefix. If a manual source build picks up the host's older
OpenSSL headers or libraries instead, point CMake at the Homebrew OpenSSL
prefix and avoid mixing a different `CMAKE_PREFIX_PATH`:

```sh
brew --prefix openssl@4
export OPENSSL_ROOT_DIR="$(brew --prefix openssl@4)"
export PATH="$(brew --prefix openssl@4)/bin:$PATH"
```

Also check `CMakeCache.txt` or the configure summary if reusing a build
directory: CMake caches the selected OpenSSL root, so a stale tree can keep
the wrong prefix until it is reconfigured. The formula should pass the
Homebrew OpenSSL prefix itself; the same rule applies to Boost's compiled
JSON/URL libraries and MiniUPnPc/ncurses discovery.

### i2pdctl TLS fallback

`i2pdctl` uses core Perl modules and an `openssl s_client` fallback for HTTPS
when `IO::Socket::SSL` is unavailable. The formula wraps `i2pdctl` so the
Homebrew `openssl@4` `bin` directory is on its `PATH`. If you invoke the
script outside that wrapper or `openssl` is missing or mismatched, add the
Homebrew `openssl@4` `bin` directory to `PATH` as above. Do not install CPAN
modules or switch to a cleartext URL to work around a TLS path problem.

### SELinux and AppArmor on the Homebrew prefix

The Fedora `i2pd-selinux` policy labels `/usr/bin/i2pd`, `/usr/bin/i2pd-tui`,
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd` and `/var/log/i2pd`. It does not
label `/home/linuxbrew/.linuxbrew` or an arbitrary custom Homebrew prefix.
Likewise, the Debian AppArmor profile targets `/usr/bin/i2pd`, not a Homebrew
path. On an SELinux-enforcing or AppArmor-enabled host, the Homebrew binary
and prefix paths can be denied by the host policy. Do not disable SELinux or
AppArmor, set permissive domains, or use `chcon` as a workaround. Use the
distribution package on that host, or write and maintain an explicit local
policy for the exact Homebrew prefix and paths with the host's normal
`semanage fcontext`/`restorecon` or AppArmor tooling.

### Privileged ports

The Homebrew process runs as an unprivileged user and Homebrew's service
integration does not grant `CAP_NET_BIND_SERVICE`. Binding a port below 1024
(for example 443) therefore fails unless the host administrator grants the
capability through a separate privileged mechanism. Use unprivileged ports
(HTTP proxy `4444`, SOCKS proxy `4447`, or the random transport range
`9111-30776`) or a privileged forwarder/firewall rule. On an enforcing
SELinux host, privileged ports also need the policy's
`openi2pd_bind_privileged_ports` boolean, which is off by default; see
[SELinux policy](SELINUX.md).

### Upgrade, configuration and removal

`brew upgrade openi2pd` replaces the Cellar build and reruns `post_install_steps`,
which leaves existing files under `$(brew --prefix)/etc/i2pd` untouched.
`brew uninstall openi2pd` removes the linked binaries and Cellar files, but
Homebrew does not treat your prefix `etc`/`var` configuration and state as
package content; back up keys and state and remove them manually only when
you no longer need the router identity. Do not delete the router keys or
`i2pd.lock` while the daemon may be running.

## Validation status

[Run 53302644514](https://github.com/daviduhden/openi2pd/actions/runs/53302644514)
on post-release commit `942358557` built the published 4.3.1 archive and
passed Linux x86_64 and ARM64 style, strict audit, source build, version,
linkage and formula tests after the formula test was corrected to expect the
`OpenI2Pd version` banner. The
[official tap](https://github.com/daviduhden/homebrew-openi2pd/commit/4337827967f7861dabe9277d9f08ecceab71a857)
uses the same formula; its independent formula validation run `53302665808`
passed on both architectures. Earlier project run `53301174348` and tap
run `53301280872` failed only that pre-fix version assertion.

[Run 53098398827](https://github.com/daviduhden/openi2pd/actions/runs/53098398827)
on post-release commit `4aed8768c` built the published 4.3.0 archive and
passed Linux x86_64 and ARM64 style, strict audit, source build, version,
linkage and formula tests. The
[official tap](https://github.com/daviduhden/homebrew-openi2pd/commit/961eda9e565704097937ad268c14cd5a29733c4d)
uses the same formula; its independent formula validation run
`53114167482` passed on both architectures.

Historical runs: [52054832762](https://github.com/daviduhden/openi2pd/actions/runs/52054832762)
on `083c2f235` used the 4.1.0 source archive;
[52099468814](https://github.com/daviduhden/openi2pd/actions/runs/52099468814)
on `52f4c4fcd` built the published 4.2.0 archive and passed the Linux
x86_64 and ARM64 installation, version, linkage and formula tests. The
[earlier tap commit](https://github.com/daviduhden/homebrew-openi2pd/commit/749b1c667afe3d52368fdf2cc1d2625f95058e00)
and [tap checks](https://github.com/daviduhden/homebrew-openi2pd/actions/runs/52100509262)
recorded that earlier formula.

The earlier ARM64 job `161093812265` stopped with an illegal instruction
on Neoverse-V3. The revised formula targets ARMv8-A and lets Homebrew
set the library search path. The successful ARM64 job `161096759443`
ran on Neoverse-N2. It cannot identify the original failing instruction.
The workflow inspects service metadata without starting a service.
Live service behavior, upgrades and bottle relocation need separate checks.
