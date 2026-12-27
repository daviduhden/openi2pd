<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->

# Native torrent verification history through 2d41b35c2

The early Linux/GCC 16 checkpoint reported CTest 20/20, including
`test-torrent-bencode` and `test-tui-protocol`. No run ID or SHA was
recorded in that note. It cannot establish current test coverage.
The following historical notes predate later changes to worker
reservations, storage and Android. Preserve their original scope.
For current procedures see [torrent tests](../../docs/torrent/testing.md).

## Related transport and client cases
- SSU2 receive lifecycle adds pending-node/wake allocation failure, original
  exception identity, queue retry and exact 2500-packet/FIFO controls.
- Streaming sendstate adds reinjection preparation failures at first/later
  packet acquisitions and list nodes, preserving prior queued data and the
  successful multichunk prefix order. These are native ownership tests, not
  a live torrent/Java-peer interoperability guarantee.

- `test-ssu2-receive-lifecycle`: handler-owned receive allocation after owner
  and executor destruction, cancelled pool reuse and never-run pending reads.
  These transport controls do not establish torrent or owner-execution parity.

- `test-torrents-requests`: actual writer-observed CANCEL framing, Fast tuple
  retirement and choke semantics, exact Reject parsing, canceled responses,
  allocation rollback and atomic selection epochs. No live Java peer is used.
- `test-ssu2-proxy-lifecycle`: real partial control reads, run/attempt/retry
  admission, terminal method refusal and executor-independent retained buffers.
- `TorrentSafTransferTest`: deterministic positive short transfers, EOF/zero,
  cancellation and exceptions through the helper used by both broker paths.


## Perl

```sh
perl -c tools/scripts/i2pdctl
prove -v tools/tests/i2pdctl.t
```

- The Test::More suite preserves `exec`, `raw_info` and `info` output and exit
  codes using fake I2PControl responses; no Python comparison target remains.
- Invalid arguments/JSON, missing URL/password, HTTP errors, Unicode names,
  self-signed TLS fallback, proxy-environment isolation, repeated-request
  stability and responses larger than the configured bound are covered.
- `perlcritic --profile .perlcriticrc tools/scripts/i2pdctl` is optional; CTest
  registers it only with `-DI2PD_PERL_CRITIC=ON`.
- Verify no Python invocation remains in CMake/Make/docs/CI and no Perl
  runtime dependency is added to the daemon; `perl-portability.t` enforces the
  source/build-consumer side.

## I2PSnark parity increment

The manual Linux workflow registers four additional CTest regressions:
`test-torrents-magnet`, `test-torrents-engine-interop`,
`test-torrents-dht-interop` and `test-torrents-comments`. These cover conflicting
magnet topics and escapes, tracker hints, v1 construction/roundtrip/infohash,
explicit empty tracker lists, fixed node/identity lengths and opaque tokens,
and comment age timestamps/Unicode bounds/local moderation. The TUI protocol
test includes paused-tracker command syntax; Android adds `TorrentControlTest`.
The existing torrent parser fuzzer now invokes magnet and comment parsers.
All are prepared only: pending CI compilation and pending CI tests. None
establishes live interoperability with Java or OS capability separation.

The continuation adds automatic-piece-size, creation-option/progress and
canonical/empty bencode regressions; advanced creation/cancellation request
parsing; anonymous rating-only comments; and `test-torrent-storage-worker`.
The latter exercises the real exec-ed backend, TorrentFile integration,
read-only/writable handles, bounds, symlinks/hardlinks and denied network
capabilities on Linux. Code 77 is limited to root or explicitly unsupported
kernel isolation; operational failures on a supported kernel fail the test.
Android `TorrentMetadataJniTest` prepares native single/multi-file hashing and
rejection vectors. The manual Android workflow builds its instrumentation APK;
execution on a device remains pending. The parser fuzzer also covers local
state and advanced administrative requests. None has been run locally.

The new `test-torrent-payload-storage` exercises bounded backend transfers, pieces
crossing files, zero-length-file fragment suppression, failed persistence,
unavailable capabilities and the saving gate. OpenBSD registers
`test-torrent-storage-openbsd` for pre-pledge supervision and replacement without
runtime exec; the on-demand OpenBSD broker is disabled and its target skips with 77. Android `src/test` now runs framework-free
`TorrentSafPolicyTest` (range wraparound, export growth/commit, document identity,
shorter-document extension) and `TorrentSafGrantsTest` (shared-tree reference
counting) in `testDebugUnitTest`. Instrumentation still includes
`TorrentSafStorageTest` path/range rejection; realistic provider fixtures,
nonseekable/revoked/ENOSPC/corrupted documents, same-length replacement, broker
death and seccomp-negative device runs remain pending. These sources have not
been executed locally.

Prepared (not run): `test-torrent-storage-lifecycle` covers no-clobber promotion,
interrupted same-inode completion, metadata chunking/replacement, traversal,
symlink/hardlink refusal and fixed staging-slot exhaustion. The payload test
also verifies that invalidating a previously seeded piece clears torrent-wide
completion. Android adds cancellation wire and fault-provider fixtures; actual
cross-process death/rebind and persisted-grant exercises remain pending.

Prepared Linux targets `test-router-storage` and
`test-torrents-dht-persistence` cover fixed-name atomic router state, failed
callbacks without fallback, DHT format/callback limits, metadata block reads and
legacy-name authorization. OpenBSD policy regressions cover the configured
storage-worker restriction to preopened IPC. Android adds same-size document
replacement rejection. All are pending manual CI compilation and tests.

The DHT/PEX continuation prepares `test-torrents-dht-protocol` (KRPC envelope
goldens and malformed prefixes, compact node/peer decoders, token store with
per-node quota/replay/expiry, per-peer routing cap, raw-frame budget, port
clamping and state-record validation) and `test-torrents-pex` (PEX `added` and
`i2p_dht` hint decoders, candidate-table dedupe/capacity/TTL/backoff/admission
windows and stop/remove purge). `fuzz-torrents-krpc` drives the envelope and
compact decoders plus the token/limiter helpers; `fuzz-torrents-extensions`
drives the PEX/hint decoders and candidate policy. Both fuzzers are registered
in `tests/CMakeLists.txt` under `WITH_FUZZERS` and in both target lists of the
manual `validation.yml` fuzzing lane; both tests are in the focused torrent
selection of the Linux OpenSSL branch workflows. These sources are registered
but have not been compiled or run.
