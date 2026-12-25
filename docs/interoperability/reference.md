<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability reference.
-->

# Reference

## Stable Java reference

- Repository: `https://github.com/i2p/i2p.i2p` and
  `https://i2pgit.org/I2P_Developers/i2p.i2p.git`.
- Release: `i2p-2.14.1`, annotated tag object
  `1e85daffd1d5ab4add91a0fc7af30525dcca2808`, peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`.
- Publication date: 2026-11-06. Read-only analysis checkout:
  `/tmp/opencode/i2p-java-2.14.1` during audit sessions; never vendored,
  compiled or linked.
- Router/API version `0.9.71` on network ID 2.

## Native reference

openi2pd `4.1.0` is the latest published stable release and remains
the historical validated artifact. The current `main` worktree is
implemented statically with Pending CI compilation and Pending CI tests
until a fresh manual matrix passes on its commit.

## Upstream i2pd comparison

`PurpleI2P/i2pd:openssl` is reviewed read-only through
`faa91061690f7f404bc018d1d5c02379f6a3b83f`; per-commit dispositions and
the adopted peer-rate decay live in
[upstream-sync.md](../upstream-sync.md). No upstream source tree is
merged or built automatically.

## Authority order

Specifications and accepted proposals take precedence over Java source
behavior, followed by the stable Java 2.14.1 implementation, historical
authorized evidence, upstream i2pd and the current fork. Record every
intentional divergence in [known-differences.md](known-differences.md).
