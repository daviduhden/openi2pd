<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Diagnosing build and test regressions

| Symptom | First evidence to collect | Next comparison |
|---|---|---|
| Configuration stops | First failed required probe and selected headers | Compare provider family, imported targets and cached paths in a clean build directory. |
| Compilation fails on one platform | First diagnostic and full target command | Check direct includes, feature macros and SDK names against successful jobs. |
| MSVC reports C2220 | Locate the accompanying warning in the same translation unit. | For C4456 compare nested names with enclosing variables, including test inputs and their serialized forms. |
| Mixed HTTP request times out | Check which side received the Streaming SYN and whether the reply LeaseSet arrived. | Inspect the Java destination key field width during signature verification and reply bundling for unpublished clients. |
| Private input generation fails to compile | Compare the decoded record with the reader result in `privsep/Protocol.h`. | The reader wraps the integer. The decoded record already stores its value. Inspect the inner build log for the same error in Fedora mock. |
| Installed consumer fails to link | Installed package config and link line | Compare static library order and transitive dependencies with the producer. |
| A test hangs or crashes | JUnit, last completed operation and symbolized stack | Trace pending callbacks, timers and shutdown ordering. A timeout alone cannot identify the cause. |
| Package loses a file | Staged install manifest and archive listing | Compare component selection, destination prefix and package split. |
| Upgrade appears to lose settings | Check the version pair, startup marker and applied bandwidth in each isolated run. | Separate changed file bytes from a configuration path or precedence change. Keep keys and private logs out of artifacts. |
| Homebrew verification exits 132 | ARM64 job 161093812265 stopped at `i2pd --version` on Neoverse-V3. | Compare the compiler target, CPU features and loaded libraries. A repeat under a debugger may stop on a handled feature probe. Check the original exit independently. |

Keep the exact revision and toolchain with each report. Add a focused
regression and repeat the failing configuration and its successful siblings.
Consult the [test guide](testing.md) and [CI matrix](ci/VALIDATION-MATRIX.md).
