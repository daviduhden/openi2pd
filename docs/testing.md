<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Testing a change

Follow the [build guide](development/README.md) with `BUILD_TESTING=ON`.
From the repository root, list available tests before selecting a subset.

```sh
ctest --test-dir out/native -N
ctest --test-dir out/native --output-on-failure --no-tests=error --output-junit results.xml
```

Use the matching configuration with a multi-configuration generator.
`OPENI2PD_TEST_LOG_LEVEL` controls diagnostic output for native tests
(default `info`). Remove identities, tokens and local paths from reports.

Use a fresh build directory per sanitizer. Configure with `BUILD_TESTING=ON`
and `WITH_STATIC=OFF`. Rebuild the affected libraries as well as tests.

| Purpose | Enable |
|---|---|
| Memory errors | `WITH_ADDRSANITIZER` |
| Undefined behavior | `WITH_UNDEFSANITIZER` |
| Combined checks and fuzzing | `WITH_ADDRSANITIZER` and `WITH_UNDEFSANITIZER` |
| Data races | `WITH_THREADSANITIZER` |
| Leaks in isolation | `WITH_LEAKSANITIZER` |

The [standalone LeakSanitizer runtime](https://clang.llvm.org/docs/LeakSanitizer.html)
links without address instrumentation. It requires its own dynamic Unix
desktop build and a successful runtime link probe. The ASan jobs also
enable leak detection where available. Keep each result with its exact
configuration. Avoid using sanitizer builds for production traffic.

Record the first failure, platform, compiler, provider and revision.
A skipped platform fixture leaves the behavior unverified.

For [interoperability](interoperability/test-matrix.md), use isolated
routers, fresh identities and synthetic data. Establish same-implementation
controls, swap peer roles, check actual data and repeat after restart.
Keep fixture provenance separate from the Java version under test.

## Fuzz targets

Use Clang with `WITH_FUZZERS=ON`, `BUILD_TESTING=ON`, `WITH_ADDRSANITIZER=ON`,
`WITH_UNDEFSANITIZER=ON` and `WITH_TORRENTS=ON`. Select the matching corpus under
`tests/fuzz/corpus/`. See [CI](ci.md) for bounded smoke runs.

- `fuzz-tui-protocol` — request/response parser, field encoder, framing.
- `fuzz-http-parser` — request/response parser, URL decoder, chunk merger and tunnel header transformer.
- `fuzz-protocol-bounds` — IdentityEx, LeaseSet, I2NP and RouterInfo parsers.
- `fuzz-log-record` — bounded/sanitized log record snapshot.
- `fuzz-privsep-protocol` — worker frame, log/config payload and network-batch decoders.
- `fuzz-torrents-parsers` — bencode, metainfo, peer block, DHT node parsers.
- `fuzz-torrents-krpc` — KRPC envelope, token and error decoders.
- `fuzz-torrents-extensions` — PEX and BEP 10 extension payloads.
- `fuzz-i2np-policy` — I2NP dispatch predicates, expiry and clove allowlists.
- `fuzz-ntcp2-blocks` — SessionConfirmed block ordering and handshake padding tables.
- `fuzz-sam-control` — SAM HELLO/parameter/frame parsers.
- `fuzz-i2cp-message` — I2CP SEND MESSAGE wire parser.
- `fuzz-i2np-database` — DatabaseSearchReply body parser.
- `fuzz-base-blinding` — Base32/Base64 decoders and strict b33 parsing.
- `fuzz-signature-der` — ECDSA P-521 DER sizing and verification with a fixed identity.
