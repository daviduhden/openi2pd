<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# SAM HELLO evidence

The supervisor can use `sam-report.pl` to summarize a single approved
[SAM probe](../sam-version-probe.pl) run for TEST-0424. It reads a completed
local TSV and never contacts either bridge. No sample results are bundled.

```text
perl tests/interop/reports/sam-report.pl TSV NEW_DIR STATUS NATIVE_SHA JAVA_SHA PLATFORM ARCH COMPILER PROVIDER SECONDS
```

Capture stdout directly in a fresh regular TSV file, keep stderr separate
and preserve the probe's own exit status even when it fails. Use a private
workspace and a new output directory under an existing trusted parent.
The SHA arguments are full lowercase Git commits for openi2pd and the
[pinned Java release](../../../docs/parity/reference.md), in that order.
The next four arguments identify the native build and accept 1 to 64 ASCII
letters, digits, periods, underscores, plus signs or hyphens. Record the
probe's total elapsed time in whole seconds from 0 to 3600.

The reporter expects the LF-terminated header and all eight cases in probe
order, up to 4096 bytes total. It checks each requested range and expected
reply against its own table. Update both tables together after reviewing
any protocol change. Both listeners must meet every expectation.

| Exit | Meaning |
|---|---|
| 0 | All replies matched and the probe exited successfully. |
| 1 | At least one observed reply differed and the probe returned 1. |
| 2 | Evidence is missing, malformed, incomplete or inconsistent with the probe exit status. |

Argument and output errors also terminate unsuccessfully. Preserve the
original TSV and logs with `sam.json`, JUnit `sam.xml` and `sam.md`. The latter
can be appended to the GitHub job summary. On incomplete runs, observed
mismatches in intact rows remain failures and all other rows are errors.
Do not treat partial output as an accepted run. Record process provenance
separately. The reporter cannot authenticate the listeners, verify the
build metadata or confirm payload delivery.

Pending supervisor checks include truncated, repeated, reordered and
oversized input, changed expected values, both peers returning the same
incorrect version, an interrupted probe after a mismatch, a stale output
directory and a disagreement between the TSV and the process status.
