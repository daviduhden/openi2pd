<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Blocking dependencies

| Owner | Dependency | Evidence required to unblock |
|---|---|---|
| SEC-4502 | The Daybreak Blue results for the provider worker and retained route review are unavailable. Hardware-key authentication is required. | Obtain the authorized reports with scope and revision. Preserve submitted work, check accessible sources and never infer a verdict from an unavailable response. |
| Release candidate push (REL-4501) | RESOLVED 2026-12-31 with explicit user authorization: CodeQL default setup was changed to `state=not-configured`; automatic push scanning is inactive and repository workflows remain manual-only. | Recheck read-only before each authorized push. Do not re-enable automatic CodeQL without resolving the manual-only workflow policy. |
| Validation campaign (REL-4501) | RESOLVED 2027-01-01 for 4.3.0: all 18 required manual workflows succeeded on exact commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` and the release was published as `v4.3.0`; protected Android signing review was recorded. | Keep per-prompt authorization for any future dispatch or publication; do not infer authority from the 4.3.0 campaign, and retain any repository-protection recommendations separately without changing administrator settings implicitly. |
| Release candidate evidence (REL-4501) | RESOLVED 2027-01-01: commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` passed all 18 required manual workflows; signed tag `v4.3.0` object `f10597a4aa577bb576b607ceaa308306e1ce0616`, 104 published assets, both manifests verified after download, source archive independently reproduced as `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`, and stable/latest release published. | Preserve the tag/release; future candidate changes need a fresh exact-SHA campaign. Residual manual visual/PE/device and optional-lane checks remain listed in the release notes and checklist. |
| Distribution | Optional platform coverage | Booted Fedora Atomic, installer upgrades, device migration and optional Windows clients need separate evidence. See [4.2.0](../../docs/releases/4.2.0.md#release-evidence) for the prior baseline and [4.3.0](../../docs/releases/4.3.0.md#release-evidence) for the published 4.3.0 scope. |
| VALIDATION-0431 | Debian and Devuan unstable archive dependency closure | `libnet-ssleay-perl` on the inspected snapshot required an unavailable `perl-openssl-abi-3` package, preventing the Lintian install after the build. Recheck on an updated archive snapshot or authorize a documented external-dependency exception; retain resolver, build and smoke logs separately. |
| OpenI2Pd 4.3.1 exact-SHA evidence (REL-4501 / VALIDATION-4538) | Pending authorized manual campaign on frozen candidate SHA; no `v4.3.1` tag, artifact or dynamic validation is claimed yet. | Commit/push the static preparation, freeze SHA, run every required manual workflow (including protected Android signing and `github-social-preview` artifact), resolve failures, verify artifacts/checksums and publish only after green; preserve `v4.3.0` and never publish unverified artifacts. |
| Windows worker roles | AppContainer/LPAC backends for Network, Crypto and Admin | The role table requires AppContainer isolation, and those three roles currently refuse spawning with a typed error. Implement and validate the process backends without weakening the policy. |
| Windows optional applications (PORT-4504) | Manual Windows host/toolchain validation and packaging lane | Compile and exercise MSVC/MSYS2 mail/IRC with private DACL/reparse/Unicode/pipe-concurrency cases; stage provider DLL/licences only after an authorized manual campaign. Windows OpenPGP additionally needs a reviewed helper-process isolation design. |
| ReactOS experimental (`I2PD_EXPERIMENTAL_REACTOS`) | Verified Win32/ReactOS toolchain, persistent-ACL filesystem and API/console/runtime evidence | Not a validated platform; keep optional features fail-closed and do not add release artifacts/workflows without separate authorization. |
| FreeDOS experimental (`I2PD_EXPERIMENTAL_FREEDOS`/`I2PD_REMOTE_CLIENT_ONLY`) | C++23/threads/filesystem/TCP-TLS stack and protected remote gateway/client | Currently blocked/fail-closed; no toolchain, emulator validation, local IPC bridge, or artifact exists. |

Review the [validation register](PENDING-VALIDATIONS.md) for individual
jobs. A blocked publication does not prevent independent static work.
