<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Blocking dependencies

| Owner | Dependency | Evidence required to unblock |
|---|---|---|
| Future pushes | Managed CodeQL permissions for REL-420 and the formatting push expired with those operations | Recheck read-only against the correct fork and follow [Git policy](../workflows/GIT-POLICY.md). Never change repository settings as a workaround. |
| Distribution | Optional platform coverage | Booted Fedora Atomic, installer upgrades and device migration need separate evidence. See [4.2.0](../../docs/releases/4.2.0.md#release-evidence) for the signed APK and package scope. |

Review the [validation register](PENDING-VALIDATIONS.md) for individual
jobs. A blocked publication does not prevent independent static work.
