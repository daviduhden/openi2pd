<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Nix and NixOS packaging templates

This directory contains unvalidated local templates for openi2pd 4.3.0:

- `openi2pd.nix` is a package expression taking `src` and `version`
  parameters, defaulting to this checkout and `4.3.0`. It builds with
  CMake and Ninja, sets `WITH_LIBRARY=OFF`, installs no `/etc` or `/var`
  paths and carries no fetcher hash or lockfile.
- `nixos-module.nix` defines `services.openi2pd`, disabled by default,
  with the preserved `i2pd.service` unit name, `i2pd` account/group,
  foreground `SIGINT` service, `KillMode=mixed`, `TimeoutStopSec=660`,
  the canonical `OPENI2PD_RESTART=systemd-v1` exit-75 restart contract,
  compatible systemd hardening and `0700` state, runtime and log
  directories.
- `README.md` documents local evaluation and conflicts with the upstream
  `i2pd` package/module.

Callers can import the package with `callPackage`, set
`services.openi2pd.package` or an overlay, and supply their own verified
source parameter. Nothing here is a flake, a lockfile, a binary cache or
a published NixOS/nixpkgs package.

Development sources accept `withMail`, `withOpenpgp`, `withIrc` and
`withOtr` in `callPackage`. All default to false. OpenPGP requires Mail
and the `pkg-config`, `gpgme` (2.3.1+ below 3) and `gnupg` (2.4.6+
below 3) inputs; OTR requires IRC. The default router-only package adds
no provider inputs, and the package selection is independent of the
NixOS service.

These files are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**. See [docs/packaging/NIX.md](../../docs/packaging/NIX.md)
for configuration, conflict guidance and pending validation.
