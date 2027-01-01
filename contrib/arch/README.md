<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Arch Linux packaging

This directory contains native pacman/makepkg directories for OpenI2Pd,
prepared for the 4.3.1 release while the tracked recipes remain pinned to
the published 4.3.0 source archive and checksum until publication:

- [`openi2pd/`](openi2pd/README.md) — stable recipe pinned to the published
  `v4.3.0` source release, SHA-256 pinned to
  `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`,
  matching `contrib/rpm/source.sha256` and the recipe's `PKGBUILD`,
  built with CMake/Ninja and split into `openi2pd`, `openi2pd-tui`,
  `openi2pd-tools` and `openi2pd-doc`.
- [`openi2pd-git/`](openi2pd-git/README.md) — rolling git variant with
  `pkgver()` and matching split packages that provide/conflict with the
  stable family.

Both recipes install the systemd unit and `sysusers.d`/`tmpfiles.d` policy
through `I2PD_SERVICE_MANAGER=systemd`, ship no `/var` payload, and do not
enable or start the daemon on install. They install no libraries/headers
and have no separate I2PSnark package; `WITH_LIBRARY=OFF` and
`WITH_TORRENTS=ON` are used.

These recipes are maintained in-tree only; no Arch official repository or
AUR publication is implied. See each package README for local
`makepkg`, `.SRCINFO`, namcap, clean-chroot and `pacman -U` commands.
