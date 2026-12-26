<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability validation status.
-->

# Reading interoperability results

The 4.2.0 descriptions summarize source inspection and prepared scenarios.
A result from v4.1.0 or a different commit cannot establish compatibility
for the current source tree.

A useful report identifies both revisions, the Java tag, platform, crypto
provider, topology, test case, direction, expected result and actual
result. Include the run and job links. Remove private keys, session tokens
and user destinations from excerpts.

A parser result establishes how one implementation treats a particular
byte sequence. An identity exchange covers the selected keys and signature
formats. A live exchange establishes only the roles and payloads that
completed. Report timeouts, missing cases and skipped jobs separately.
Bidirectional evidence requires successful exchanges with the roles reversed
on the same revisions.

See the [test matrix](test-matrix.md) and [CI coverage](../ci/VALIDATION-MATRIX.md).
