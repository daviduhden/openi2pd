<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Blocking dependencies

| Owner | Dependency | Evidence required to unblock |
|---|---|---|
| SEC-4502 | The Daybreak Blue results for the provider worker and retained route review are unavailable. Hardware-key authentication is required. | Obtain the authorized reports with scope and revision. Preserve submitted work, check accessible sources and never infer a verdict from an unavailable response. |
| Future pushes | Managed CodeQL permissions for REL-420 and the formatting push expired with those operations | Recheck read-only against the correct fork and follow [Git policy](../workflows/GIT-POLICY.md). Never change repository settings as a workaround. |
| Distribution | Optional platform coverage | Booted Fedora Atomic, installer upgrades and device migration need separate evidence. See [4.2.0](../../docs/releases/4.2.0.md#release-evidence) for the signed APK and package scope. |
| VALIDATION-0431 | Debian and Devuan unstable archive dependency closure | `libnet-ssleay-perl` on the inspected snapshot required an unavailable `perl-openssl-abi-3` package, preventing the Lintian install after the build. Recheck on an updated archive snapshot or authorize a documented external-dependency exception; retain resolver, build and smoke logs separately. |
| Windows worker roles | AppContainer/LPAC backends for Network, Crypto and Admin | The role table requires AppContainer isolation, and those three roles currently refuse spawning with a typed error. Implement and validate the process backends without weakening the policy. |

Review the [validation register](PENDING-VALIDATIONS.md) for individual
jobs. A blocked publication does not prevent independent static work.
