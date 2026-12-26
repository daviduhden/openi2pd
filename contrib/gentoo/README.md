<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Gentoo Linux packaging template

This directory contains a local Gentoo/Portage overlay template for
openi2pd 4.2.0:

- `net-vpn/openi2pd/openi2pd-4.2.0.ebuild` builds with CMake and Ninja
  and selects OpenRC by default or systemd with the `systemd` USE flag,
  through the CMake `Service` component.
- `acct-group/i2pd/i2pd-0.ebuild` and `acct-user/i2pd/i2pd-0.ebuild`
  declare the non-login `i2pd` service account and group.
- `metadata/layout.conf`, `profiles/repo_name` and
  `net-vpn/openi2pd/metadata.xml` describe the local overlay.

The template intentionally contains no `Manifest`, `distinfo` or invented
checksum. Verify the published release source archive and generate a
local Manifest with Gentoo tooling on a Gentoo host before merging. The
package declares `KEYWORDS=""`, conflicts with `net-vpn/i2pd`, installs
the preserved `i2pd` paths and does not enable or start the service.

These files are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**. No Gentoo repository, overlay publication or local
package build has been validated for this revision. See
[docs/packaging/GENTOO.md](../../docs/packaging/GENTOO.md) for the full
contract and pending evidence.
