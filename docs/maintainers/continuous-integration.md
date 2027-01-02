<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Continuous integration

All project build and test entry workflows are **manual** (`workflow_dispatch`).
Dedicated reusable workflows use `workflow_call` only when invoked by a manual
entry workflow. No workflow should add push, pull-request, schedule or other
automatic triggers for builds or tests, and no workflow should use
`pull_request_target`.

GitHub-managed CodeQL default setup is enabled (restored 2027-01-02 with
explicit user authorization for `actions`, `c-cpp`, `go`, `java-kotlin` and
`ruby`, default query suite). Automatic push and scheduled CodeQL analysis is
expected repository security scanning and must be recorded and reviewed;
repository-owned build and test workflows remain manual-only. Its history and
the optional manual-only CodeQL procedure are described in
[GitHub security integration](../security/github-security.md#codeql-default-setup-and-manual-workflows).

## Workflow purposes

| Workflow | Purpose |
|---|---|
| `build-linux.yml` | Linux GCC/Clang floor toolchains, component install and consumer checks, optional reduced builds and Java mixed interoperability on OpenSSL 3.x and 4.x. |
| `build-linux-openssl3.yml`, `build-linux-openssl4.yml` | Separate Linux build and test lanes against OpenSSL 3.x and 4.x with GCC and Clang. |
| `build-openbsd.yml` | OpenBSD Clang and LibreSSL build, CTest, unprivileged credential checks, pledge/unveil coverage, POSIX Make front end and staged install checks. |
| `build-windows.yml` | MSYS2/Clang64 full graph and tests, MSVC selected tests/install and offline compiled Help. |
| `build-unix-ports.yml` | Experimental FreeBSD, NetBSD and macOS source builds; separate from stable release claims. |
| `build-android.yml` | Android Java 25 build, JVM tests, Lint, APK checks, JNI ABI comparison, optional API 29 emulator UI and protected production signing. |
| `validation.yml` | Generated source documentation, compile-free legal/policy/skill/workflow contracts, optional Perl quality, sanitizers (ASan/UBSan/TSan/LSan) and bounded fuzz smoke. |
| `crypto-tsan.yml` | Focused OpenSSL provider concurrency diagnostic. |
| `packaging.yml` | Service contracts, Debian packages, static musl package, container image and install/remove/purge checks. |
| `rpm-distribution.yml` | Fedora RPM and Fedora Atomic/ostree validation. |
| `debian-derivatives.yml` | Debian and Devuan package builds, Lintian and installation smoke checks. |
| `arch-artix.yml` | Arch and Artix package validation. |
| `apparmor-reproducibility.yml` | AppArmor policy checks and reproducibility validation. |
| `packaging-metadata.yml` | Packaging metadata checks and, after a verified archive digest exists, an update mode. |
| `homebrew-formula.yml` | Linux Homebrew formula validation. |
| `release-preparation.yml` | Source archive and `BUILDINFO` generation, notices and checksum preparation plus bounded recovery/soak runs. |
| `security.yml` | Manual dependency review between explicit commits and SPDX SBOM export with `SHA256SUMS`. |

Repository-internal contract workflows may exist for automation maintenance;
they do not replace product build, test or release evidence.

## Dispatching a workflow

Select the intended `main` revision and record its full commit SHA before
dispatch. Use `workflow_dispatch` on that ref and choose inputs explicitly
from the workflow definition. For example:

```sh
gh workflow run "Security" --ref main \
  -f base_ref=main -f head_ref=<reviewed-sha>
```

The Security workflow resolves its inputs to full commit SHAs and rejects
ambiguous refs. Check the input names and defaults in the workflow file
before dispatch; do not guess from the browser form. For Android signing,
follow [release process](release-process.md): the protected signing
environment may require a reviewer, and a separate signing run needs the
unsigned artifact ID, run ID and expected commit together.

A workflow run records its own commit, workflow revision, attempt and inputs.
If the workflow file revision differs from the source revision for a
deliberate rebuild, record both and ensure the build verifies the expected
source commit. Do not assume that a run on `main` tested a candidate unless
its source commit matches the candidate SHA. A rerun is separate evidence:
record the new attempt and inspect whether it ran the same exact inputs.

## Interpreting results

For each run, inspect job status, attempt, selected inputs, logs, warnings,
skips and uploaded artifacts:

- A cancelled run, an incomplete job or a skipped required test does not
  establish coverage. Record the gap and rerun or cover it separately.
- Review compiler and test warnings even when the job succeeded. Distinguish
  project findings from external toolchain or runner notices; retain the
  diagnostics in the review record.
- A successful build does not demonstrate service installation, package
  upgrade, protected signing, device UI, live peer interoperability or
  sandbox enforcement in a different lane. Match each claim to the job that
  exercised it.
- Download artifacts in a clean directory after checking their GitHub run
  and artifact metadata. Verify checksums and `.BUILDINFO` against the
  expected source revision before using or publishing them.
- Historical release evidence applies only to its recorded commit and
  attempts. It does not validate later source or changed toolchains.

Record the full source SHA, workflow revision, attempt, inputs, toolchain
and dependency versions, platform, job results, skips, warning disposition
and artifact digests for each required gate. Keep unexplained failures or
missing evidence blocking until resolved.

## Source checks

Compile-free source checks are prepared for the manual CI lanes, including
documentation link checks, branding validation, workflow contracts,
ShellCheck and Perl::Critic. Run them through an authorized workflow on the
selected revision; do not present an ad hoc local run as validation or commit
generated build output or documentation artifacts. The manual workflows
upload evidence with short retention.
