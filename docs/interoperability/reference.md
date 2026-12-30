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

Some checked-in fixtures originate from `i2p-2.13.0`. Keep that provenance
when comparing them with newer implementations. See the
[fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md).

## Native implementations

The [4.2.0 release record](../releases/4.2.0.md#release-evidence) covers
the mixed exchanges tested on `083c2f235`. The [version table](versions.md)
distinguishes product versions from network and worker protocols.

The [upstream review](../upstream-sync.md) identifies the last examined
commit on the `openssl` branch of `PurpleI2P/i2pd` and the disposition
of each later change in the comparison.
Use the [I2P specifications](../protocols/README.md) to interpret message
formats and [known differences](known-differences.md) to identify local
policy choices.
