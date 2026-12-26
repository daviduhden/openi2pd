<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Security review guide

Trace data from the public listener to the parser, authenticated owner
and final effect. Check size limits before allocation, bound pending
work and ensure rejected inputs leave prior state intact. Check
[object lifetime](security/memory-safety-2026.md) across cancellation.

For storage changes, review path ownership, private file permissions,
atomic replacement and failure recovery. A delegated operation must
fail closed if the worker is unavailable. Compare the
[process capabilities](security/process-capabilities.md) for each OS.

Report potential vulnerabilities through the private channel in the
[security policy](https://github.com/daviduhden/openi2pd/security/policy). Keep sensitive reproductions
out of public issues.
