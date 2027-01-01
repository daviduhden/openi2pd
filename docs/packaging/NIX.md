<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/NIX.

Documents the local Nix package and NixOS module templates, preserved
identities and pending validation.
-->

# Nix and NixOS templates

The Nix and NixOS templates live under [`contrib/nix/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/nix):
[`openi2pd.nix`](https://github.com/daviduhden/openi2pd/blob/main/contrib/nix/openi2pd.nix) is a local-source
package expression and [`nixos-module.nix`](https://github.com/daviduhden/openi2pd/blob/main/contrib/nix/nixos-module.nix)
defines `services.openi2pd`. They target OpenI2Pd 4.3.1 and are local
templates rather than a published nixpkgs package, flake, binary cache
or NixOS module.

**Source review only.** Build and runtime tests are pending. These include
a NixOS VM boot and service startup. No binary cache has been published.

## Package expression

`openi2pd.nix` takes `src` and `version` parameters. `src` defaults to
this checkout (`../..` relative to the expression) and `version`
defaults to `"4.3.1"`; callers that use a published archive must supply
their own verified `src` and matching `version` through `callPackage`
or an overlay. The template contains no fetcher call, fetch hash or
`flake.lock`; do not invent a hash or commit a lockfile for an
unverified source.

The default [source filter](https://nixos.org/manual/nixpkgs/stable/#function-library-lib.sources.cleanSourceWith)
excludes Git metadata and internal project records before copying the
checkout into the store. Start from a clean tree without private state.
The caller controls the contents of an explicit `src`.

The build uses `stdenv.mkDerivation` with `cmake` and `ninja`, plus
Boost, OpenSSL, zlib, MiniUPnPc and ncurses inputs. It passes
`WITH_LIBRARY=OFF`, `WITH_BINARY=ON`, `I2PD_BUILD_TUI=ON`,
`I2PD_BUILD_TOOLS=ON`, `I2PD_INSTALL_DOCS=ON`,
`I2PD_INSTALL_CONFIG=OFF`, `-DI2PD_SERVICE_MANAGER=none` and
`BUILD_TESTING=OFF`. The package therefore owns only Nix store paths
under its output prefix, not `/etc` or `/var` paths. `i2pdctl` is a Perl
script; the template includes Perl in the build inputs for shebang
handling, and any runtime wrapper or module path update must be
verified on a real Nix host.

For a development checkout, pass `withMail = true;` or
`withIrc = true;` to `callPackage` to include the corresponding
[Unix client](README.md#optional-unix-clients) in the output.
`withOtr = true;` requires `withIrc = true;` and adds `pkg-config`
to the native inputs and `libotr` and `libgcrypt` to the target
inputs. `withOpenpgp = true;` requires `withMail = true;` and adds
`pkg-config` to the native inputs plus `gpgme` and `gnupg` to the
target inputs; the nixpkgs attributes supplying the provider and
engine must satisfy GPGME 2.3.1+ (< 3) and GnuPG 2.4.6+ (< 3).
The template does not pass `I2PD_GPGME_BACKPORT=ON`, so a selected
older 1.x package is rejected by `I2PD_APPLICATIONS_REQUIRED=ON`.
The four switches default to false. The OpenPGP build exports
`compile_commands.json` and checks for `I2PD_HAVE_OPENPGP=1` and
`I2PD_HAVE_GPGME_IMPORT=1`; the default router-only output adds no
provider inputs. Check each resulting output for its selected commands
and section 1 manuals. A client selection does not enable any service.

Use a disposable Nix environment to evaluate the local expression.

```sh
nix-build -E '
  let pkgs = import <nixpkgs> { };
  in pkgs.callPackage ./contrib/nix/openi2pd.nix { }
'
```

This command is illustrative and has not run on this revision. Do not
add a fetcher hash to make it evaluate against an unverified archive;
verify a release archive outside the template and pass it explicitly.

## NixOS module and service identity

`nixos-module.nix` adds the option namespace `services.openi2pd`, kept
separate from the upstream `services.i2pd` interface, but the created
systemd unit remains `i2pd.service` (`systemd.services.i2pd`). The
module is disabled by default through `lib.mkEnableOption` and guarded
by `lib.mkIf cfg.enable`; installing the package never enables or
starts a service. A user must set `services.openi2pd.enable = true` and
supply a package, for example through an overlay or
`services.openi2pd.package = pkgs.callPackage ./contrib/nix/openi2pd.nix { };`.

The module creates the `i2pd` group and system user (home
`/var/lib/i2pd`) if enabled and runs the foreground daemon with
`--service --foreground`, command-line configuration paths
`/etc/i2pd/i2pd.conf`, `/etc/i2pd/tunnels.conf`,
`/etc/i2pd/tunnels.conf.d`, certificate path from the package
`share/i2pd/certificates`, data path `/var/lib/i2pd`, pidfile
`/run/i2pd/i2pd.pid` and `--log=stdout`. `StateDirectory`,
`RuntimeDirectory` and `LogsDirectory` use `i2pd` with modes `0700`,
`UMask=0077`, `User=i2pd`, `Group=i2pd` and working directory
`/var/lib/i2pd`.
Reload uses the `kill` executable from the coreutils store path
to send `SIGHUP` to the main process. It reloads tunnel definitions.

The unit contract matches the canonical packaged service for the
relevant controls: `Type=exec`, `KillSignal=SIGINT`, `KillMode=mixed`,
`TimeoutStopSec=660`, `SendSIGKILL=yes`, `Restart=on-failure`,
`RestartSec=5`, `StartLimitIntervalSec=300`, `StartLimitBurst=5`,
`LimitNOFILE=8192`, `NoNewPrivileges`, and the frozen journal identifier
`open-i2pd`. The module also sets the canonical TUI restart contract:
`environment.OPENI2PD_RESTART = "systemd-v1"` together with
`SuccessExitStatus=75` and `RestartForceExitStatus=75`. Keep these three
settings together; exit status `75` follows a completed ordered shutdown
and makes systemd start a fresh generation. The unit has no readiness
notification and does not claim that a successful start means the router
joined the network. Configuration under `/etc/i2pd` is operator-managed
and is not package-owned; state under `/var/lib/i2pd` persists outside the
Nix store. Keep the configured directories private and back up keys,
`i2pcontrol.passwd` and `sybil-analysis/` blocklist/reports when those
opt-in features are used.

The unit enables the canonical hardening directives that are compatible
with the module's paths: `RestrictAddressFamilies=AF_UNIX AF_INET
AF_INET6 AF_NETLINK`, `ProtectKernelLogs`, `MemoryDenyWriteExecute`,
`NoNewPrivileges`, `ProtectSystem=strict`, `ProtectHome`, `PrivateTmp`,
`ProtectControlGroups`, `ProtectKernelModules`, `ProtectKernelTunables`,
`ProtectClock`, `ProtectHostname`, `RestrictNamespaces`,
`RestrictRealtime`, `RestrictSUIDSGID`, `LockPersonality`,
`SystemCallArchitectures=native` and an empty
`CapabilityBoundingSet`. As in the canonical unit, `PrivateDevices` and
`SystemCallFilter` are intentionally omitted; `log = syslog` needs
`/dev/log` and no tested system-call allow-list exists for OpenSSL,
networking and the workers.

The template does not install an AppArmor or SELinux policy or a sysusers
or tmpfiles snippet. The TUI component supplies desktop assets derived from
the canonical openi2pd symbol; see the
[brand guidelines](../design/BRAND-GUIDELINES.md) and
[iconography](../design/ICONOGRAPHY.md). On NixOS,
the module itself creates the account and directories when enabled. The
listed hardening and restart settings remain **Source review only**;
build, service startup, TUI restart, diagnostics and hardening validation
remain pending manual NixOS testing.

## Upstream `i2pd` conflicts

Nixpkgs and NixOS may already provide an upstream `i2pd` package and
`services.i2pd` module. Both projects install `/usr`-style binaries or
store paths named `i2pd`/`i2pd-tui` and the same Linux configuration and
state paths; never enable both modules or install both packages in one
system profile. Stop the other service, back up `/etc/i2pd` and
`/var/lib/i2pd` privately, and remove the other package or module entry
before switching. The option namespace `services.openi2pd` does not
make the `i2pd.service` unit compatible with simultaneous enablement of
upstream `services.i2pd`. No upstream package or module is modified by
this repository, and no NixOS channel or nixpkgs pull request is
implied.

## Pending validation

Pending evidence includes evaluation against a pinned nixpkgs revision,
build/install of the local-source and verified-archive paths, the
`i2pdctl` Perl runtime path, NixOS module evaluation, `nixos-rebuild`
test, systemd service enable/start/stop/restart, 660-second stop
behavior, `0700` directory ownership, upgrade/rollback with persistent
state and a conflict test against upstream `i2pd`. No result is claimed
for the current revision.
