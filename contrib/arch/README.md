<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Arch Linux packaging

This directory contains native pacman/makepkg directories for OpenI2Pd,
targeting the published 4.3.1 release:

- [`openi2pd/`](openi2pd/README.md) — stable recipe pinned to the published
  `v4.3.1` source release, SHA-256 pinned to
  `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`,
  matching `contrib/rpm/source.sha256` and the recipe's `PKGBUILD`,
  built with CMake/Ninja and split into `openi2pd`, `openi2pd-tui`,
  `openi2pd-tools` and `openi2pd-doc`.
- [`openi2pd-git/`](openi2pd-git/README.md) — rolling git variant pinned to
  reviewed main commit `3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8`, with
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
