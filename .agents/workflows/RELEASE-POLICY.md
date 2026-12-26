<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Release authority

A checklist describes mechanics. Only the current request can authorize
a campaign. Record separate scope for main, manual validation, signing,
tag creation, release publication and downstream repositories. Respect
external approvals and the [Git policy](GIT-POLICY.md).

Read the [release skill](../skills/openi2pd-release/SKILL.md) and
[maintainer checklist](../../docs/releases/RELEASE-CHECKLIST.md).
Require a final independent review and successful evidence for the
same published main SHA. Verify the signed annotated tag when signing
is available, final asset hashes, release visibility and download bytes.
A correction after publication requires a new version. Never inherit
permission from an archived campaign.
