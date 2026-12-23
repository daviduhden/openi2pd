# Packaging and CI maintainer notes

These notes cover the manual packaging validation helpers in this
directory and the workflows that call them. All of the workflows are
manual-only (`workflow_dispatch`); they create artifacts and evidence
only and never tag, sign, publish, commit or push. Agents must not
dispatch workflows or run builds, tests or VM jobs locally. Local work
is static review plus compile-free checks.

## Workflows and helpers

- `.github/workflows/rpm-distribution.yml` runs the Fedora RPM build
  matrix, SELinux policy compilation, a privileged mock rebuild and the
  optional Fedora Cloud and bootc VM jobs. It declares `contents: read`
  and pinned checkout/upload actions.
- `.github/workflows/homebrew-formula.yml` validates the Linux formula on
  x86_64 and arm64 runners and can build source bottles as artifacts.
- `.github/workflows/packaging-metadata.yml` runs the metadata
  synchronizer check and, on an explicit write dispatch, prepares a patch
  in the workspace. It never commits or pushes.
- `contrib/ci/fedora-rpm-build.sh` runs in a Fedora container as root. It
  installs build packages with dnf, verifies the local source archive
  and manifest, builds the SRPM/binary RPMs (and an optional release-2
  upgrade set for the VM job), checks package split/payloads/scripts/
  checksums, runs `rpmlint` and writes `SHA256SUMS` and `BUILDINFO` into
  the workspace output directory.
- `contrib/ci/fedora-vm-test.sh` boots a Fedora Cloud qcow2 image with
  QEMU and runs the traditional install/upgrade/remove validation.
- `contrib/ci/fedora-atomic-vm-test.sh` builds a derived bootc image,
  converts it to qcow2 with bootc-image-builder and boots it with KVM for
  the bootc/rpm-ostree validation oneshot.

The workflows consume `contrib/rpm/i2pd.spec`, `contrib/selinux/openi2pd.*`,
`contrib/homebrew/Formula/openi2pd.rb`,
`tools/scripts/update-packaging-metadata.pl` and the compile-free
`tests/check-selinux-policy.cmake` contract; keep those packaging inputs
and checkers synchronized with these helpers.

## Pre-release RPM source archive

The published v4.1.0 release source asset predates the current SELinux
policy, packaging metadata and confined-worker changes. For manual CI of
the current main revision while the product version remains 4.1.0, the
RPM workflows build a deterministic source archive from the checked-out
commit inside the runner:

```text
git archive --format=tar --prefix=openi2pd-<version>/ HEAD | gzip -n
```

They name it `openi2pd-<version>-source.tar.gz`, create a temporary
`dist/source.sha256` matching that archive, copy both the archive (under
the spec Source0 basename) and the temporary manifest (as
`SOURCES/source.sha256`) into the rpmbuild tree, and record the commit in
`BUILDINFO` and workflow provenance. The workflows do not download the
old release asset and do not modify the tracked
`contrib/rpm/source.sha256`. That tracked checksum and the spec release
URL remain the authority for official releases; the metadata updater
updates them when a new release is published.

## Container images and image discovery

The Fedora matrix defaults to `fedora:44`, `fedora:45` and
`fedora:rawhide`. The `pinned_images` dispatch input switches to reviewed
manifest digests embedded in the workflow; refresh those digests
deliberately rather than assuming a moving tag is reproducible.
`selinux-policy`, mock and VM jobs use Fedora 45. The Cloud VM helper
discovers the newest matching `Fedora-Cloud-...qcow2` under
`dl.fedoraproject.org/pub/fedora/linux/releases/<release>/Cloud/x86_64/images/`,
downloads a checksum file and verifies SHA-256 before boot. A mirror can
be supplied with `FEDORA_CLOUD_BASE_URL`; no checksum check may be
skipped. The bootc base image defaults to
`quay.io/fedora/fedora-bootc:45`, and the builder defaults to
`quay.io/centos-bootc/bootc-image-builder:latest`; the builder tag is
not digest-pinned, so record the inspected image identity from the
artifact and review a pin before treating a run as release evidence.

## VM requirements

- Traditional VM: QEMU, `cloud-localds`, SSH client/keygen, curl and
  network access for the Cloud image and guest repositories. KVM is used
  when `/dev/kvm` is present and read/write; otherwise the helper falls
  back to TCG and may be much slower. Cloud-init creates a temporary
  `ci` user with a temporary SSH key; the private key stays in the
  temporary runner directory and is not uploaded.
- Atomic VM: a real `/dev/kvm` device is mandatory and checked before
  anything is built; a missing or inaccessible device fails clearly.
  Rootful podman plus `uidmap` is required for bootc-image-builder and
  the builder container uses `--privileged` to create the qcow2 disk.
  The guest validation oneshot runs on boot, emits
  `OPENI2PD_BOOTC_CHECK_OK` and final `PASS`/`FAIL` markers to the
  serial console and powers off; the host asserts the markers and keeps
  the serial log. The base and builder image tags are not pinned.

## Validated in containers versus real VMs

Container jobs validate the RPM build and split, package payload paths
and ownership, absence of `/var/lib/i2pd` and `/var/log/i2pd` payload,
`config(noreplace)`, systemd macro expansion, provides/requires,
checksums, `rpm -K`, `rpmlint` warnings versus errors, desktop-file
validation, SELinux policy compilation and the metadata/static
contracts. They do not boot a kernel or prove SELinux enforcement,
systemd service behavior, sysusers/tmpfiles, AVC absence, upgrade
preservation or immutable `/usr` behavior.

The Fedora Cloud VM validates the real service lifecycle, SELinux
enforcing mode, loaded policy and labels, sysusers/tmpfiles ownership and
modes, disabled-by-default service state, start/restart/stop without
i2pd AVCs, a local release-2 upgrade preserving `/etc/i2pd/i2pd.conf`
and `/var/lib/i2pd` markers, and removal preserving `/var/lib/i2pd`.
Debuginfo/debugsource packages are verified in the RPM build job but are
excluded from VM/Atomic installs to keep the guest payload focused on
runtime packages. The traditional VM does not test a full reboot or
rollback.

The Atomic VM validates a derived bootc image's `bootc container lint`,
read-only `/usr`, bootc or rpm-ostree status when available, SELinux
enforcing/labels, sysusers/tmpfiles directories, systemd unit
verification, i2pd start/stop without AVCs and `/etc` plus
`/var/lib/i2pd` writable markers. It does not replace a Fedora Atomic
rpm-ostree layered-install/reboot test; point `BOOTC_BASE_IMAGE` at a
reviewed image to exercise another host and document any rpm-ostree
limitation.

The mock job runs in a privileged container and may fail because cgroups
or container privileges do not provide a usable mock buildroot. Its
failure is not masked; use a VM runner if the container cannot support
mock. Homebrew jobs require the runner's Homebrew installation and
network for dependency bottles and online audit; `ubuntu-24.04-arm` is a
separate runner label and fails if unavailable. Homebrew bottles are
evidence only and are never published.
