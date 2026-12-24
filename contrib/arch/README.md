<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Arch Linux packaging

This directory contains native pacman/makepkg directories for openi2pd:

- [`openi2pd/`](openi2pd/README.md) — stable `v4.1.0` source release,
  SHA-256 pinned to `c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3`,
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
