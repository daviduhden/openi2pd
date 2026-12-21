<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Changelog.
-->

# Changelog

## 4.0.0 — Unreleased

This is the first planned stable release under the openi2pd name.
See the [release notes](RELEASE.md) for deployment limits and the
[historical changelog](ChangeLog) for earlier development and upstream entries.

### Stability work awaiting candidate CI

- The daemon locks the data directory before key creation, checks stored
  identities and transport key pairs and drains pending RouterInfo writes
  before releasing the storage backend.

- The Unix daemon coalesces signals atomically and checks the owner,
  link count and inode of its locked PID file before changing it.
- Tunnel builds reject a failed required garlic wrapper. RouterInfo retries
  track the active publication. The ephemeral X25519 queue releases keys
  independently of the queue owner's lifetime.
- SAM bounds pending datagram work and checks session identity before
  delivery. The TUI rejects overlong commands instead of sending a prefix.
- I2PSnark verifies stored pieces incrementally, avoids holding the piece
  mutex during storage writes and rejects stale completion events.
- Android checks request cancellation and broker identity during SAF
  transfers. A provider may already have written a partial document.
- Distribution metadata uses 4.0.0. Windows uninstall preserves unrelated
  files. Candidate archives carry revision and SHA-256 information.

The product change preserves the I2P network identifier, router protocol
version and existing data formats. No release tag has been created.
