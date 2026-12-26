<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Recurring errors

Historical [compiler evidence](../audits/ci/COMPILATION-ERRORS.md)
includes Boost.Asio timer overload drift, removed address formatting
overloads and signed size conversions. Compare the supported versions,
use the project address formatter and distinguish timer cancellation
from socket cancellation.

When a test fails early, compare its input with the production schema
before interpreting a later assertion. For asynchronous reads, wait
under a single deadline for actual completion. A single poll can run
before readiness. See [test evidence](../audits/ci/TEST-FAILURES.md).
