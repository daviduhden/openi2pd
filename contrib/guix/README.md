<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# GNU Guix packaging templates

This directory contains unvalidated GNU Guix templates for openi2pd 4.3.0:

- `openi2pd.scm` defines `(openi2pd-package)` and the exported
  `openi2pd` package variable. It uses `cmake-build-system`, explicit
  Ninja, a caller-supplied source with a local-file default and version
  `4.3.0`; no base32 hash, fetcher or lockfile is invented.
- `openi2pd-service.scm` defines `openi2pd-service-type` extending
  `shepherd-root-service-type`, with the `i2pd` account/group, `/etc/i2pd`
  configuration paths, `0700` state/runtime/log directories, a foreground
  service and a `SIGINT` stop with a 660-second grace period.
- `README.md` documents local use, explicit service declaration and the
  Shepherd process-group caveat.

The package installs only store paths and does not install a service. The
service is not enabled until the operator adds it to the operating-system
services list. Callers with a verified source archive pass their own
source and version to `openi2pd-package`; nothing here is a published
Guix channel or binary substitute.

Development sources accept `#:mail?`, `#:openpgp?`, `#:irc?` and
`#:otr?` in `openi2pd-package`. All default to `#f`. OpenPGP requires
Mail and selects the `gpgme-2` (2.3.1+) and `gnupg` (2.4.6+) packages
from `(gnu packages gnupg)` plus `pkg-config`; the plain `gpgme`
variable is still 1.x. OTR requires IRC. The default router-only package
adds no provider inputs, and the package selection is independent of
the Shepherd service.

These files are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**. See [docs/packaging/GUIX.md](../../docs/packaging/GUIX.md)
for configuration, caveats and pending validation.
