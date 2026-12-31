<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Blocking dependencies

| Owner | Dependency | Evidence required to unblock |
|---|---|---|
| SEC-4502 | The Daybreak Blue results for the provider worker and retained route review are unavailable. Hardware-key authentication is required. | Obtain the authorized reports with scope and revision. Preserve submitted work, check accessible sources and never infer a verdict from an unavailable response. |
| Release candidate push (REL-4501) | Managed CodeQL default setup remains `state=configured` with automatic push scans on `daviduhden/openi2pd`, and repository Git policy requires commits to remain local while it is configured | Do not push, dispatch, tag or publish from this worktree while default setup remains configured. The supervisor must resolve the policy conflict; never disable or bypass repository protections. |
| Validation campaign (REL-4501) | `validation-supervisor` exists but has no protection rules, self-review prevention is disabled, admin bypass is allowed, and repository variables remain pinned to `build-linux.yml`/`d309dd6ef8da1d821c13eb0cacbd357e8b04bb48` | Configure protected independent review and campaign-scoped variables for the exact candidate SHA before dispatch, per [SUPERVISOR-APPROVAL](../../.agents/audits/ci/SUPERVISOR-APPROVAL.md). |
| Release candidate evidence (REL-4501) | No clean committed candidate SHA, fresh manual CI evidence, `v4.3.0` tag, source archive or verified artifacts exists; latest Linux run `52772305414` failed five I2PSnark jobs | Resolve the push and approval blockers, run the required manual campaign on the exact candidate, and record real results before tagging or publishing. |
| Distribution | Optional platform coverage | Booted Fedora Atomic, installer upgrades, device migration and optional Windows clients need separate evidence. See [4.2.0](../../docs/releases/4.2.0.md#release-evidence) for the signed APK and package scope and [4.3.0](../../docs/releases/4.3.0.md#release-evidence) for the pending candidate. |
| VALIDATION-0431 | Debian and Devuan unstable archive dependency closure | `libnet-ssleay-perl` on the inspected snapshot required an unavailable `perl-openssl-abi-3` package, preventing the Lintian install after the build. Recheck on an updated archive snapshot or authorize a documented external-dependency exception; retain resolver, build and smoke logs separately. |
| Windows worker roles | AppContainer/LPAC backends for Network, Crypto and Admin | The role table requires AppContainer isolation, and those three roles currently refuse spawning with a typed error. Implement and validate the process backends without weakening the policy. |
| Windows optional applications (PORT-4504) | Manual Windows host/toolchain validation and packaging lane | Compile and exercise MSVC/MSYS2 mail/IRC with private DACL/reparse/Unicode/pipe-concurrency cases; stage provider DLL/licences only after an authorized manual campaign. Windows OpenPGP additionally needs a reviewed helper-process isolation design. |
| ReactOS experimental (`I2PD_EXPERIMENTAL_REACTOS`) | Verified Win32/ReactOS toolchain, persistent-ACL filesystem and API/console/runtime evidence | Not a validated platform; keep optional features fail-closed and do not add release artifacts/workflows without separate authorization. |
| FreeDOS experimental (`I2PD_EXPERIMENTAL_FREEDOS`/`I2PD_REMOTE_CLIENT_ONLY`) | C++23/threads/filesystem/TCP-TLS stack and protected remote gateway/client | Currently blocked/fail-closed; no toolchain, emulator validation, local IPC bridge, or artifact exists. |

Review the [validation register](PENDING-VALIDATIONS.md) for individual
jobs. A blocked publication does not prevent independent static work.
