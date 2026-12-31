<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability reference.
-->

# Reference implementations

## I2P Java

The comparison uses [i2p-2.14.1](https://github.com/i2p/i2p.i2p/tree/i2p-2.14.1),
published November 6, 2026. Its annotated tag object is
`1e85daffd1d5ab4add91a0fc7af30525dcca2808` and its commit is
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. The [upstream repository](https://i2pgit.org/I2P_Developers/i2p.i2p)
provides the Java implementation. The desktop router runs independently
of Java.

The checked-in parser fixtures originate from the historical `i2p-2.13.0`
corpus at `9134f808337b401e8e53c73734c81fab04280c9d`, not from the
`i2p-2.14.1` target. The static validator checks their hashes and source
citations against that 2.13.0 corpus commit. The 2.14.1 pin above is
source/tag evidence only: the fixture bytes and expected results have not
been re-derived for 2.14.1, and no differential or loopback run is recorded
for the current source. Keep the historical corpus and current target
checkouts separate and treat the [fixture matrix](validation.md#current-target-and-fixture-statuses)
as pending for SAM 3.3, MetaLeaseSet, DLM `0x12` (parse-only, fail-closed
with no encrypted reply), DSRM, tunnel windows, BlindingInfo, Datagram2/3
and the other listed scenarios. See the
[fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
and [FIXTURES](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/FIXTURES.md).

## Native implementations

The [4.2.0 release record](../releases/4.2.0.md#release-evidence) records
historical mixed exchanges on `083c2f235`; it does not validate this tree.
Its Java SOCKS negative evidence was only `PROXY_PROBE_OK socks-negative reply=2`, while
the tightened probe requires `reply=2,4` plus EOF and has no current run.
The [version table](versions.md) distinguishes product versions from
network and worker protocols.

The [upstream review](../upstream-sync.md) identifies the last examined
commit on the `openssl` branch of `PurpleI2P/i2pd` and the disposition
of each later change in the comparison.
Use the [I2P specifications](../protocols/README.md) to interpret message
formats and [known differences](known-differences.md) to identify local
policy choices.
