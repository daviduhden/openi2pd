<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Diagnosing build and test regressions

| Symptom | First evidence to collect | Next comparison |
|---|---|---|
| Configuration stops | First failed required probe and selected headers | Compare provider family, imported targets and cached paths in a clean build directory. |
| Compilation fails on one platform | First diagnostic and full target command | Check direct includes, feature macros and SDK names against successful jobs. |
| Installed consumer fails to link | Installed package config and link line | Compare static library order and transitive dependencies with the producer. |
| A test hangs or crashes | JUnit, last completed operation and symbolized stack | Trace pending callbacks, timers and shutdown ordering. A timeout alone cannot identify the cause. |
| Package loses a file | Staged install manifest and archive listing | Compare component selection, destination prefix and package split. |

Keep the exact revision and toolchain with each report. Add a focused
regression and repeat the failing configuration and its successful siblings.
Consult the [test guide](testing.md) and [CI matrix](ci/VALIDATION-MATRIX.md).
