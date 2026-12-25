<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability validation status.
-->

# Validation

Static review is complete for the contracts recorded in
[protocols.md](protocols.md), with per-item evidence in
[INTEROPERABILITY.md](../INTEROPERABILITY.md) and the parity TSV
registers. Dynamic interoperability is **not** claimed for the current
worktree.

- Historical releases (`v4.1.0`, commits `79cf34a95`, `b41a608d2`,
  `129e44979`) have separate validated evidence that does not apply to
  later edits.
- Current prepared lanes include parser vectors, Java/native identity
  signing, isolated loopback mixed-router I2CP exchange on netid 42,
  and platform/sanitizer/packaging workflows.
- Every manual campaign requires supervisor approval and exact-SHA
  recording. See [SUPERVISOR-APPROVAL.md](../ci/SUPERVISOR-APPROVAL.md)
  and [PENDING-VALIDATIONS.md](../ci/PENDING-VALIDATIONS.md).
- Do not promote a row from `STATICALLY_ALIGNED` or
  `BIDIRECTIONAL_STATIC_REVIEW` to dynamic `BIDIRECTIONAL_VERIFIED`
  without recorded run evidence on that commit.
