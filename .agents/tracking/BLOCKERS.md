<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Blocking dependencies

| Owner | Dependency | Evidence required to unblock |
|---|---|---|
| REL-420 | Managed CodeQL default setup returned configured on December 26 | Recheck read-only against the correct fork and follow [Git policy](../workflows/GIT-POLICY.md). Never change repository settings as a workaround. |
| Release validation | Local main diverges from the published evidence | Manual dispatch is authorized for this campaign only. Verify a published candidate before dispatch. |
| Distribution | Signing and platform-specific checks | Confirm protected Android signer identity, installer upgrades, Homebrew ARM64 and package artifacts against one revision. |

Review the [validation register](PENDING-VALIDATIONS.md) for individual
jobs. A blocked publication does not prevent independent static work.
