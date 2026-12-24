<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/FEDORA-ATOMIC.

Documents Fedora Atomic and bootc use of the Fedora RPM package set.

-->

# Fedora Atomic and bootc

The Fedora RPM package set described in [Fedora RPM packages](FEDORA.md) is
intended to be usable both on traditional Fedora installations and on image-based
Fedora systems. That includes Silverblue, Kinoite, Sway Atomic, Budgie Atomic,
Fedora CoreOS, Universal Blue and Secureblue-style images, using `rpm-ostree`
or `bootc` image builds.

This is **Implemented / static**, **Pending CI compilation** and **Pending
CI tests** packaging that awaits manual CI and real VM validation. Historical
manual run `51415543068` failed in the Fedora build/SELinux paths, the Mock
rebuild timed out, and the Atomic VM lane lacked `/dev/kvm` on the hosted
runner; the Cloud VM was not reached after the earlier build failures.
Static corrections await a fresh manual run. No Fedora Atomic or bootc image
has been booted and verified for these changes, and the current single-boot
bootc helper does not validate rpm-ostree layering/override/rollback or bootc
upgrade/rollback. The manual workflow pins the Fedora bootc and builder
image digests when `pinned_images` is selected, and offers an explicit
`atomic_tcg` opt-in for slow TCG when KVM is absent. The commands below are
operating guidance, not a validation claim. See the [packaging overview](README.md),
[compatibility matrix](COMPATIBILITY.md),
[reproducibility notes](REPRODUCIBILITY.md), [Fedora RPM packages](FEDORA.md)
and [SELinux policy](SELINUX.md).

## Why the same RPM works on Atomic

An image-based Fedora system does not have a writable `/usr` managed by the
package manager and does not run traditional package scriptlets against a live
root filesystem. The RPMs were adjusted to be declarative so the same package
set can be baked into an image or layered with `rpm-ostree`:

- No runtime writes under `/usr`. The package payload is immutable and any
  change to `/usr` belongs to a new image/deployment. Never edit `/usr` or
  author `/usr/etc` defaults in a running system; bootc/ostree manage `/usr`
  as immutable image content.
- The service account and directories are declared through `sysusers.d` and
  `tmpfiles.d` (`/usr/lib/sysusers.d/i2pd.conf` and
  `/usr/lib/tmpfiles.d/i2pd.conf`), not through imperative
  `useradd`/`groupadd` calls. The systemd unit also declares
  `StateDirectory=`, `RuntimeDirectory=` and `LogsDirectory=` for the router
  directories.
- No `/var` files or symlinks are shipped as package payload, including no
  `/var` SELinux ghost entry. State under `/var/lib/i2pd`, `/var/log/i2pd`
  and runtime files under `/run/i2pd` are created at boot/start and persist
  outside package ownership.
- An inactive service is not started by package installation; an
  administrator or image build enables it explicitly. Package installation
  leaves the service disabled by default; check the systemd vendor preset
  and enable the unit only as a deliberate image-build or runtime choice.
- Package scriptlets do not download from the Internet or assume interactive
  input.
- SELinux policy updates are handled by the `rpm-ostree` transaction or the
  `bootc` image build/policy store, rather than by a mutable live-root
  package installation. The policy subpackage is still selected through the
  same package-set dependency rules.
- `/etc` configuration is a mutable overlay managed by the ostree/bootc
  three-way merge: local edits survive deployments and rollbacks when the
  merge succeeds, but conflicts are resolved against the old/new image
  defaults. Some ostree/bootc deployments configure `/etc` as
  `etc.transient` (a transient `/etc` reset/reconstructed across upgrades
  or rollbacks); check the deployed configuration and do not assume `/etc`
  edits are universally durable. `/var` state persists across deployments
  so keys, netDb and torrent data are not replaced by a new image, but a
  rollback or reset may still retain state that the new image expects to
  migrate. Rollback survival is therefore not validated by a single boot;
  see the limitations below.

The preserved technical identifiers are the same as for the traditional RPM:
`i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`, `i2pd-doc`, `i2pd.service`,
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and
`/usr/share/i2pd`. The product name `openi2pd` remains the visible identity,
but the `/etc/openi2pd`/`/var/lib/openi2pd` alternative paths are intentionally
not introduced; changing persisted paths requires a separate migration.

## rpm-ostree: install, override, rebase and rollback

Use `rpm-ostree` from a non-root account with `sudo`. Layer the locally built
RPMs and reboot into the new deployment:

```sh
sudo rpm-ostree install ./i2pd-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tui-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-tools-4.1.0-1.fc44.x86_64.rpm \
  ./i2pd-doc-4.1.0-1.fc44.noarch.rpm
sudo systemctl reboot
```

On an SELinux-enabled image, the rich dependency brings in `i2pd-selinux`
with the same package transaction; explicitly include the policy RPM when
installing from a local directory or when the package set is assembled without
dependency resolution.

If a base image already contains an `i2pd` package, use an override rather
than layering a second copy. `override replace` substitutes the base package
with the locally built replacement:

```sh
sudo rpm-ostree override replace ./i2pd-4.1.0-1.fc44.x86_64.rpm
sudo rpm-ostree status
sudo systemctl reboot
```

`override remove` removes a base-image package; `uninstall` removes packages
that were layered by `rpm-ostree`:

```sh
sudo rpm-ostree uninstall i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc
sudo rpm-ostree override remove i2pd
```

Changing the base image is a rebase. The target syntax depends on the configured
ostree remote or container image reference:

```sh
sudo rpm-ostree rebase <remote>:<ref>
sudo rpm-ostree status
sudo rpm-ostree rollback
sudo rpm-ostree reset
```

`rpm-ostree rollback` selects the previous deployment; `rpm-ostree reset`
removes all layered packages and overrides. Confirm the active deployment and
its layered packages with `rpm-ostree status`. A reboot is required before a
new deployment, override, rebase or rollback becomes the running system.

## bootc image builds

With `bootc`, the packages are baked into a bootable container image. Build a
Containerfile in a temporary directory, keeping the RPMs and the image build
context together. The image-install layer must clean package-manager and
runtime residue before `bootc container lint --fatal-warnings`; do not add a
local validation script or systemd unit under `/usr/local` to the shipped
image:

```dockerfile
FROM quay.io/fedora/fedora-bootc:44
COPY i2pd-4.1.0-1.fc44.x86_64.rpm \
     i2pd-tui-4.1.0-1.fc44.x86_64.rpm \
     i2pd-tools-4.1.0-1.fc44.x86_64.rpm \
     i2pd-doc-4.1.0-1.fc44.noarch.rpm \
     i2pd-selinux-4.1.0-1.fc44.noarch.rpm /tmp/rpms/
RUN dnf install -y --setopt=install_weak_deps=False \
      --setopt=localpkg_gpgcheck=False --nogpgcheck /tmp/rpms/i2pd-*.rpm \
    && dnf clean all \
    && rm -rf /tmp/rpms /var/cache/dnf /var/cache/libdnf5 /var/lib/dnf \
       /var/log/dnf5.log* /run/dnf /run/selinux-policy \
       /run/i2pd /var/lib/i2pd /var/log/i2pd \
    && bootc container lint --fatal-warnings
```

Package installation leaves `i2pd.service` disabled by default. If the image
should start the router at boot, enable it explicitly in the image build
(evaluating the effect on `bootc container lint`), or manage enablement as a
runtime systemd preset/administrator action. The packaged unit remains
inactive until enabled; a distribution vendor preset can change that
behavior, so inspect `systemctl is-enabled i2pd` in the built image. A
build-time enable is optional and not performed by the RPM scriptlets.

Build and switch to the image with the usual bootc workflow:

```sh
sudo podman build -t localhost/openi2pd-bootc:4.1.0 .
sudo bootc switch localhost/openi2pd-bootc:4.1.0
sudo bootc upgrade
sudo bootc rollback
```

The exact image reference used with `bootc switch` depends on where the image
is published; when switching to an image available only in local podman
storage, select the local containers-storage transport as appropriate for
your bootc version. `bootc upgrade` pulls a newer image for the same
reference; `bootc rollback` selects the previous deployment.
`bootc container lint` checks the built image for bootc compatibility; it is
not a substitute for a real VM boot and service/SELinux test.

No custom runtime writes to `/usr` are permitted, and do not author
`/usr/etc` defaults by hand. Bake package defaults and policy into the image
through the RPMs or a reviewed image build, or layer a package with
`rpm-ostree`; do not edit files under `/usr` on a running deployment.
Configuration belongs in `/etc/i2pd` as the mutable overlay managed by the
ostree/bootc three-way merge, and state belongs in `/var`. If the deployment
uses `etc.transient`, `/etc` is transient and local configuration must be
reapplied from image defaults or another managed mechanism rather than
assumed to survive upgrades and rollbacks.

## Verify service and SELinux behavior

After rebooting into the deployment, verify that installation did not enable
or start the router implicitly (expect `disabled` unless a local systemd preset
enables it) and enable it only when intended:

```sh
systemctl is-enabled i2pd
systemctl status i2pd
sudo systemctl enable --now i2pd
journalctl -u i2pd -f
```

The unit runs the router as the `i2pd` account with `NoNewPrivileges=yes` and
`ProtectSystem=strict`. Enabling it explicitly writes the local systemd
enablement state; that state is mutable configuration, not a package-owned
`/usr` change. On a faulted stop or upgrade, the unit's 660-second stop budget
still applies after the deployment is booted.

SELinux policy is part of the image or layered transaction. On an
SELinux-enforcing host verify it after the reboot:

```sh
getenforce
sudo semodule -l | grep openi2pd
ls -Z /usr/bin/i2pd /usr/bin/i2pd-tui /etc/i2pd /var/lib/i2pd \
  /run/i2pd /var/log/i2pd
sudo ausearch -m AVC -ts recent
```

`rpm-ostree` and bootc rebuild the SELinux policy store for the new
deployment, so a package-installed policy module should be active after the
reboot without manually running `semodule -i`. Package scriptlet
`semanage port` labels are not a substitute for image-level policy: if
default port labels are required in an immutable image, verify them after
the transaction or add the port labels explicitly in the image build. If
local labels are wrong or
files were copied into place manually, apply persistent file contexts with
`semanage fcontext` and `restorecon`; use a full filesystem relabel only when
the policy store and deployment are otherwise consistent:

```sh
sudo touch /.autorelabel
sudo systemctl reboot
```

Do not use `chcon`, disable enforcing, put the router or workers in permissive
or unconfined domains, add `dontaudit` rules or run `audit2allow` to hide
local denials. Correct the file context, port label, boolean or path instead.
See [SELinux policy](SELINUX.md) for the policy contract.

## Configuration, state and rollback

Configuration under `/etc/i2pd` is handled through the ostree/bootc
three-way merge between the previous image default, the new image default
and local `/etc` edits. On an ostree-based system, inspect local differences
from the deployed defaults with:

```sh
sudo ostree admin config-diff
```

Local edits usually survive image upgrades and rollbacks when the merge has
no conflict, but they are not an unconditional guarantee: conflicts require
resolution, and deployments configured with `etc.transient` treat `/etc` as
transient rather than persistent. Put persistent router keys, netDb, torrent
payloads and logs under `/var/lib/i2pd` and `/var/log/i2pd`, not under
`/usr` or `/etc`. A rollback changes the booted `/usr` and default policy,
but `/var` state is retained; use a backup and the
[upgrade checklist](../user-guide/install.md) before changing router
identity or configuration. A manually enabled unit is local systemd state;
verify it is enabled or masked as intended after a rollback. Rollback and
etc.transient behavior are not validated by the current single-boot helper:
rpm-ostree layering/override/rollback and bootc upgrade/rollback remain
unvalidated until dedicated multi-deployment VM tests pass.

## Limitations and validation status

- A container build alone is not proof of Atomic or bootc correctness. SELinux
  enforcement, policy installation, first-boot sysusers/tmpfiles creation,
  service enablement, stop budgets and rollback behavior require a real VM
  boot test. Historical run `51415543068` failed in the Fedora RPM/SELinux
  compile jobs, the Mock rebuild timed out, and the Atomic VM lane lacked
  `/dev/kvm` on the hosted runner; the Cloud VM was not reached after the
  build failures. Static corrections for the RPM `pkgconfig(systemd)`
  dependency (provided by the Fedora `systemd` package) and tunable-safe
  SELinux syslog rules, SELinux `portcon` compile error, Mock timeout/log capture,
  policy scriptlet requirements and pinned bootc image digests await a
  fresh manual CI run and are not validated.
- `rpm-ostree` and bootc policy installation relies on the package's SELinux
  policy subpackage, its Fedora SELinux macro scriptlets and the image
  transaction's policy rebuild. Those policy scriptlets must be supported by
  the deployment transaction; they are not expected to modify a live running
  root. A system that disables SELinux, strips the policy subpackage or runs
  in a container without the SELinux policy store does not provide the
  intended confinement. `i2pd-selinux` is the policy subpackage name; do not
  confuse the package name with the policy module name `openi2pd` or the
  product name openi2pd. Do not author `/usr/etc` defaults or write `/usr`
  at runtime; no `/var` package payload or SELinux ghost entry is intended.
- The local RPMs and bootc Containerfile in this repository are implemented
  statically. No Atomic/bootc VM, rpm-ostree transaction, SELinux enforcing
  test, `bootc container lint` run or multi-deployment upgrade/rollback test
  has been performed for them. The current bootc helper validates only one
  booted deployment and does not establish rpm-ostree layering/override or
  bootc upgrade/rollback behavior, nor `etc.transient` persistence. Manual CI
  packaging workflows are prepared, and the published 4.1.0 artifacts remain
  the validated release set in the [4.1.0 readiness register](../release/4.1.0-readiness.md).
