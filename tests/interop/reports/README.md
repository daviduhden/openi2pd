<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# SAM HELLO and STREAM evidence

The [mixed supervisor](../mixed-router-exchange.sh) uses `sam-report.pl`
twice per approved run. The [HELLO probe](../sam-version-probe.pl)
produces TEST-0424 observations and the [stream client](../clients/sam-stream-exchange.pl)
produces TEST-4801 observations. The reporter reads local TSV files and
never contacts either bridge. No sample results are bundled. These IDs name
report contracts only; they are not execution evidence for the current tree.

```text
perl tests/interop/reports/sam-report.pl [--stream] TSV NEW_DIR STATUS NATIVE_SHA JAVA_SHA PLATFORM ARCH COMPILER PROVIDER SECONDS
```

Capture stdout directly in a fresh regular TSV file, keep stderr separate
and preserve the probe's own exit status even when it fails. Use a private
workspace and a new output directory under an existing trusted parent.
The SHA arguments are full lowercase Git commits for openi2pd and the
current [pinned Java release](../../../.agents/audits/feature-parity/reference.md), in that
order. The reporter pins the `i2p-2.14.1` comparison target
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`), not the historical `i2p-2.13.0`
fixture corpus.
The next four arguments identify the native build and accept 1 to 64 ASCII
letters, digits, periods, underscores, plus signs or hyphens. Record the
probe's total elapsed time in whole seconds from 0 to 3600.

Each file requires its exact LF-terminated header and ordered cases within
4096 bytes. The HELLO report checks eight version ranges and expected
replies on both listeners against its own table. The `--stream` report
checks the four connector/acceptor routes, both port numbers and both
byte counts against the [stream contract](../README.md#private-router-pair-and-sam-streams).
Each count includes an 11-byte prefix and a 66,048-byte body. Update the
independent tables together after reviewing any protocol change.

| Exit | Meaning |
|---|---|
| 0 | All cases matched and the probe exited successfully. |
| 1 | At least one observed HELLO reply differed and the probe returned 1. |
| 2 | Evidence is missing, malformed, incomplete or inconsistent with the probe exit status. |

Argument and output errors also terminate unsuccessfully. Preserve the
original `sam.tsv` and `sam.status` with the files in `report/`. Keep
`sam-stream.tsv`, `sam-stream.status` and `sam-stream-meta.tsv` with
`stream-report/`. Each report directory contains `sam.json`, JUnit
`sam.xml` and `sam.md` for the job summary. Keep router logs, session
keys, destinations and arbitrary peer text out of evidence.

On incomplete HELLO runs, observed mismatches in intact rows remain
failures and all other rows are errors. STREAM publishes its four rows
together after both directions and both same-router controls finish.
A stream timeout (probe exit 124) yields `TIMEOUT` for the run and
`INCONCLUSIVE` for each route. The reporter returns 2, and the supervisor
preserves the original probe status. Other incomplete or inconsistent
stream records yield `INFRASTRUCTURE_ERROR`. Partial output can never
establish a pass. The reporter cannot authenticate listeners, verify
build metadata or independently confirm payload delivery. The job still
requires clean router shutdown and final identity checks.

Pending supervisor checks include truncated, repeated, reordered and
oversized input, changed expected values, both peers returning the same
incorrect version, an interrupted probe after a mismatch, a stale output
directory and a disagreement between the TSV and the process status.
