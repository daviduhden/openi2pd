<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Artix Linux packaging

These in-tree pacman/makepkg recipes provide OpenI2Pd without a systemd
dependency. They are prepared for the 4.3.1 release while the tracked
recipes remain pinned to the published 4.3.0 source archive and checksum
until publication. They are maintained in-tree only and are not claimed
to be published in the AUR or in an Artix official repository.

## Recipes

| Directory | Package(s) | Purpose |
|---|---|---|
| `openi2pd/` | `openi2pd`, `openi2pd-tui`, `openi2pd-tools`, `openi2pd-doc` | Stable OpenI2Pd base packages (4.3.1 preparation; tracked pin 4.3.0 until publication); no init-system files and no systemd dependency. |
| `openi2pd-git/` | `openi2pd-git`, `openi2pd-git-tui`, `openi2pd-git-tools`, `openi2pd-git-doc` | Rolling git base packages that provide/conflict with the stable names. |
| `openi2pd-openrc/` | `openi2pd-openrc` | OpenRC runscript and `/etc/conf.d/i2pd`. |
| `openi2pd-runit/` | `openi2pd-runit` | runit service tree under `/etc/runit/sv/i2pd`. |
| `openi2pd-s6/` | `openi2pd-s6` | s6-rc source definition under `/etc/s6/sv/i2pd`. |
| `openi2pd-dinit/` | `openi2pd-dinit` | dinit service description at `/etc/dinit.d/i2pd`. |

The base packages set `I2PD_SERVICE_MANAGER=none`; the service packages
depend on `openi2pd` and install only the selected init files from the same
official release archive (`contrib/openrc`, `contrib/runit`,
`contrib/s6-rc/source/i2pd` and `contrib/dinit/i2pd`). Exactly one init
package should be installed. `openi2pd-git` provides `openi2pd`, so the same
service packages can be used with the git base; verify any upstream service
changes when switching variants.

The service account and private directories are declared in
`/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf`,
installed from the release archive by the base package and applied by
Artix's `esysusers` and `etmpfiles` hooks. No systemd unit,
libsystemd link or automatic service start is involved. Enable and start
the selected service with the local init tools after reviewing the
configuration. Configuration under `/etc/i2pd` is listed in `backup` so
administrator edits are preserved with normal `.pacnew`/`.pacsave`
handling.

Each package directory has its own `README.md` with local build, namcap,
clean-chroot, install and `.SRCINFO` commands. No AppArmor or SELinux
policy is installed by these recipes. Do not run package builds on a
production host; use a clean `artools`/`artix-chroot` or disposable Artix
environment.
