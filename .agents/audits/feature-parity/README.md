<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Comparing features

Start with the [feature table](FEATURE-PARITY.md) for user tasks and
the [reference version](reference.md) for source comparisons. Check
[known differences](../../../docs/interoperability/known-differences.md) before migration.

Compare observable results under the same settings, including errors,
timeouts and restart behavior. A terminal command can provide the same
operation as a Java console form without sharing its implementation.
For features that cross the network, also verify the
[wire exchange](../interoperability/INTEROPERABILITY.md) in both directions.
