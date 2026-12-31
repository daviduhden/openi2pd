<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: cpp23 migration.

Documents project documentation.

-->

# C++23 portability and ownership

## Standard and compiler floor

`CMAKE_CXX_STANDARD` is 23 with `CXX_STANDARD_REQUIRED ON` and
`CXX_EXTENSIONS OFF`. The configure step rejects GCC < 13, Clang < 17 and
MSVC < 19.35. There is no C++20 fallback.

## Deliberate modernization policy

Modern C++ usage is an explicit project objective, not only a compatibility
requirement. New and refactored code should prefer the strongest supported
facility that keeps ownership, protocol compatibility and error behavior
clear. The project deliberately permits abstractions, templates and OOP
structure even when a procedural implementation would work and no measurable
performance gain is claimed.

The policy is bounded by compiler/library availability. The baseline is GCC
13, Clang 17, MSVC 19.35 and OpenBSD base libc++ with LibreSSL. Features that
are not proven by the build probes or the manual CI matrix remain unavailable.

| Facility | Status on the declared baseline | Project use |
|---|---|---|
| concepts/constraints, folds, structured bindings | available | preferred for new generic seams and bounded parsing |
| `constexpr`/`consteval`/`constinit` | available; already used in Base/Identity-style tables | compile-time tables and invariants |
| `std::optional`/`variant`/`any` | available | optional state and closed alternatives |
| `std::expected` | language feature available; library missing on some OpenBSD libc++ | use the portable `i2p::expected` shim |
| `span`/`string_view` | available | explicit extents and non-owning text |
| `atomic<shared_ptr<T>>` | libc++ availability differs; use `AtomicSharedPtr` capability selection | immutable locale/tag snapshots retain plural-table lifetime; explicit mutex-path regressions are prepared |
| ranges/views, generic lambdas, `<=>` | available with libc++/libstdc++ support | local algorithms and comparisons |
| `chrono`, `jthread`, stop tokens | available; used by the TUI server and X25519 supplier | `Transports` still keeps its legacy join path; do not describe it as jthread-owned |
| `std::format`/`std::print` | not assumed on the OpenBSD floor | `snprintf`/existing formatting stays |
| `std::mdspan` | not assumed | no packet-buffer adoption yet |
| coroutines/executors | not assumed with the current Boost.Asio floor | remain rejected |
| modules | not assumed by CMake/toolchain matrix | no module migration |

New feature usage must be covered by a source-level regression where practical;
dynamic availability must be established by authorized CI runs, not inferred
from source inspection.

## Modernization seams and limits

- `libi2pd/Modern.h` is the shared vocabulary for enum/byte-range concepts,
  `ScopeExit`, overload composition and byte-span views. Adoption is currently
  narrow (`Identity.cpp`, `test-modern`); do not duplicate its helpers.
  `ScopeExit` cleanup must not throw and `AsByteSpan` intentionally rejects
  temporaries.
- `libi2pd/TransportConnector.h` owns outbound NTCP2/SSU2/Yggdrasil Strategy
  selection. Its context is non-owning and call-scoped; `TryConnect == false`
  means "next priority", while a pending SSU2 endpoint must return `true`.
- `Identity.cpp` uses a `constexpr` signing-key size registry and returns
  `false` for unknown types. `Log.cpp` uses a static range table; the global
  `LogLevel` enum keeps its `eNumLogLevels` sentinel.
- `TuiServer` and the X25519 supplier use `std::jthread`/stop tokens. The main
  `Transports` worker still has an explicit self-join/detach path, so jthread
  adoption is intentionally partial.
- Android-specific Java 25 source features and API limits are in
  `docs/android-java25.md`; they do not change the C++/Android wire contract.

## Applied changes

| Facility | Where | Why it improves the code |
|---|---|---|
| Optional RAII executor work guard | `libi2pd/util.*` | Owns idle service work per run; Stop releases it for immediate cancellation or an admitted-work drain. Normal completion exits rather than spinning on a stopped context. Dynamic validation pending. |
| `std::expected` (portable shim on OpenBSD libc++) | `libi2pd/TuiProtocol.h`, `tui/TuiClient.*` | Parsing and socket operations return typed errors instead of sentinel values or exceptions across the IPC boundary |
| `std::jthread` / `std::stop_token` | `daemon/TuiServer.*` | RAII thread ownership and cooperative cancellation; `Stop()` requests cancellation and joins |
| `std::jthread` / shared executor authority | `libi2pd_client/I2CP.*` | Serialized controller lifecycle joins before exclusive cancellation drain; stopped session snapshots retain executor lifetime. Static implementation; platform and sanitizer validation pending. |
| `std::span` | `libi2pd/Base.*`, `Streaming`, `tools/common/file.hpp` | Base64 encode/decode and tool/file writes receive explicit extents; pointer/length overloads remain |
| `consteval` table construction | `libi2pd/Base.cpp` | Removes lazy, racy initialization of the base64 reverse table |
| `constexpr` `std::array`/`std::optional`/ranges registry | `libi2pd/Identity.cpp` | Signing-key wire sizes are one compile-time table instead of a duplicated switch |
| `std::jthread`/`std::stop_token`/`condition_variable_any` | X25519 key supplier in `libi2pd/Transports.*`, `daemon/TuiServer.cpp` | The supplier owns cooperative cancellation; the TUI listener has no separate stop flag. The main `Transports` thread retains its explicit join/detach path. |
| Move-only `ScopeExit` guard | `libi2pd/Identity.cpp`, `libi2pd_client/AddressBook.cpp`, `libi2pd/ECIESX25519AEADRatchetSession.cpp`, torrent cached sends | Replaces the ad-hoc `Defer` and `SaveStateHelper` vocabulary; unwinds sending state if allocation/submission fails |
| Monadic `expected` helpers | `libi2pd/Expected.h`, `tests/test-modern.cpp` | `value_or`/`and_then` compose value-or-error paths without sentinel values |
| Typed memory-pool deleters | `libi2pd/util.h`, `libi2pd/NetDb.hpp` | Replaces `std::function`/`std::bind` erasure with small nested deleters and removes the member-pointer cast workaround |
| `constexpr` clove allowlist table | `libi2pd/I2NPProtocol.cpp` | One compile-time membership table instead of a switch, preserving the Java clove policy |
| Strategy interface + protocol connectors | `libi2pd/TransportConnector.h`, `Transports.cpp` | Outbound NTCP2/SSU2/Yggdrasil selection is polymorphic and isolated from peer policy |
| Concepts / abbreviated constraints | `libi2pd/TuiProtocol.h` field encoder, `libi2pd/Modern.h` | Restricts generic APIs and keeps misuse a compile-time error |
| Ranges / views | `libi2pd/Identity.cpp`, `libi2pd/Transports.cpp`, `libi2pd/Log.cpp` | Replaces hand-written scans/if-chains with constrained algorithms; no lifetime extension |
| `std::string_view` / `starts_with` / `ends_with` / `contains` | New TUI code, HTTP, base64, transport snapshots | Avoids copies and removes C++20 fallback branches |
| `std::chrono` | TUI refresh/retry scheduling; existing daemon loop | Explicit time units for non-blocking refresh and reconnect |
| `std::vector` / `std::array` ownership | `Reseed.cpp`, `HTTP.cpp`, `Base.cpp` | Replaces manual `new[]`/`delete[]` and fixed C buffers in error paths |
| `std::atomic` | `NetDb::m_IsReseeding` | Exposes reseed state without a data race |
| `std::mutex` snapshots | `Log`, `NetDb`, `Transports` | Administrative reads cannot race with router threads |
| `std::unique_ptr` ownership trees | `KadDHT`, `ClientContext`, `AddressBook` | Replaces raw child/server/storage owners and removes manual `new`/`delete` on every error path |
| RAII buffers and vectors | `Garlic`, `Reseed`, `ClientContext`, `x25519` | Tag sets, compressed files, key files and OpenSSL handles have deterministic scope |
| Scoped descriptors / `FILE*` / OpenSSL | `UnixDaemon`, `I2PControl`, `Signature`, `Gost` | Readiness pipes, pidfile guards, certificate objects and EVP handles are released exactly once |
| Endian conversion | `libi2pd/I2PEndian.h` | Windows uses `std::endian`/`std::byteswap`; Unix/Android use the platform `endian(3)` header, removing the legacy fallback and compiler intrinsics |

The datagram implementation applies shared/weak ownership and a templated RAII
invocation guard to Datagram callback slots. Registration tokens identify the
owner independently of ports; callbacks are released outside registry locks.
Callback-context reset only deactivates and cannot authorize destruction.
This adopts existing supported ownership/generic facilities, without a new
standard-library floor.

## Deliberate limits

- **Ownership was not mass-converted to smart pointers.** Router globals,
  tunnel session graphs and `shared_from_this` handlers already have explicit
  lifetimes. Replacing raw pointers mechanically would hide cycles and change
  destruction order in protocol code.
- **No `std::format` in the daemon or TUI.** The supported OpenBSD/libc++
  toolchain is not assumed to provide a complete implementation; `snprintf`
  remains in formatting-only paths.
- **No coroutines or executors.** The networking stack is Boost.Asio-based and
  converting it would be a rewrite without a protocol benefit.
- **No ABI-breaking container changes in public headers.** `Base64ToByteStream`
  keeps its pointer/length overload next to the new span overload.

## Removed legacy preprocessor branches

The following constructs were removed because the new baseline makes them
statically unreachable:

- `#if __cplusplus >= 202002L` / `< 202002L` in `Destination`, `Tag`,
  `Transports`, `AddressBook`, `ClientContext`, `I2CP`, `I2PService`, `SAM`,
  `SOCKS`, `RouterContext`.
- `BOOST_VERSION >= 105500` Asio option branch.
- Boost.Filesystem (`STD_FILESYSTEM`) and Boost.Atomic `shared_ptr` fallbacks;
  `std::filesystem` is unconditional. Shared ownership uses `AtomicSharedPtr`,
  selecting the standard specialization only when its library feature macro
  is present, with the existing mutex implementation on other targets.
- `boost/lexical_cast.hpp` Android fallback, `BOOST_ASIO_HAS_STD_ARRAY`, Boost.Bind global-placeholder workaround and the `JSON_SUPPORTED`/old-Boost fallback.
- Torrents `std::atomic_ref` capability fallback; C++23 standard usage is unconditional.
- Legacy Windows endian intrinsics (`_byteswap_*`/`__builtin_bswap*`) and the `LittleBigEndian` fallback; Windows uses C++23 `std::endian`/`std::byteswap`.
- `WITH_TUI` and `I2PD_BUILD_TESTS` aliases; `I2PD_BUILD_TUI` and `BUILD_TESTING` are canonical.
- C++20 comments on `<utility>` includes.
- C++20 fallback in `Base64EncodingBufferSize`.

## Ownership review

Before changing a queue, identify the owners during admission, timer
expiry, transfer and shutdown. An intrusive queue changes the lifetime
contract of every queued object. Profile the affected path before
choosing a replacement. A span over a packet does not keep its storage
alive. Verify socket serialization separately from buffer ownership.

When replacing exceptions with explicit error values, review startup
rollback and every public caller. A fallback on OpenBSD must preserve
the same failure semantics.

## Build probes and enforcement

The supported compiler/library floor is not assumed from `__cplusplus` alone.
`build/CMakeLists.txt` probes the facilities that affect the public build
contract:

| Probe | Gates | Fallback |
|---|---|---|
| `CheckLanguage(CXX)` / `cxx_std_23` | C++23 language and dialect flags | configure failure below the floor |
| `CheckLanguage(RC)` | Windows resource compiler only when the platform module expects it | platform RC handling |
| `CheckAtomic` | `std::atomic`/`std::atomic_ref` support and `I2PD_ATOMIC_LIBRARIES` | explicit atomic library |
| OpenSSL compile/link probes | `SSL_set1_host`/`SSL_set1_dnsname`, `EVP_KDF`, ML-KEM headers and provider calls | documented LibreSSL/OpenSSL-3 fallback paths |
| `I2PD_OPENSSL_EXPECT` | backend identity (`OpenSSL`/`LibreSSL`) stamped into configure results | fail-closed provider checks |
| wide-entry `wadd_wch` probe | ncursesw wide-character entry point | `I2PD_TUI_REQUIRED` failure |
| `I2PD_HAVE_OPENSSL_MLKEM_H` | ML-KEM header availability | runtime capability check before advertising PQ |

`tests/check-language-modernization.cmake` pins the policy phrases and the
short-header contract without compiling. `test-modern` covers
`i2p::expected`, `modern::ScopeExit` and the typed pool deleters;
`test-transport-connector` covers the outbound Strategy seam. The expected
shim is `libi2pd/Expected.h`, with `value_or`/`and_then`; `std::expected` is not
assumed on OpenBSD libc++.

## Resource release and failure handling

RedDSA signing now owns its EVP/BN contexts and scalar intermediates through
`unique_ptr` deleters and a `ScopeExit` commit/cleansing guard. Digest,
randomness and scalar-operation failures zero the signature; output may still
overlap the message. Positive, overlap and missing-input regressions are
covered by `test-eddsa`. The shared point-arithmetic helpers require a
separate review of BIGNUM errors before claiming allocation-fault safety.

## Shared owner publication

The shared-pointer capability wrapper now has an explicit backend template
selector for regression coverage. Existing source callers use its default;
all consumers must be rebuilt after this internal template change. Native and
mutex branches share strong compare-exchange ownership semantics. Retired
stored values and replaced expected values release outside the mutex, with
reentrant-deleter coverage. This selection leaves persistent and wire
formats unchanged.

## Borrowed storage and readiness

Encoding table accessors now return fixed-extent std::span views over static
storage, without a NUL terminator. HashedStorage accepts a span and iterates
its extent; netDb, profiles, address book and fixtures no longer repeat an
independent 32/64 count. Encoded bytes and on-disk shard layout are unchanged.
The internal/public header interface requires consumers to rebuild together.

Client-service readiness separates lifecycle and per-wait state using shared
identities, weak destination references, serialized timer operations and
callback snapshots. This adopts explicit ownership and revocation rather
than treating a stopped event loop as drained. For changes in this area,
exercise cancellation, repeated start and stop, and delayed completions
under the [sanitizer configurations](testing.md). See the
[build system](build-system.md) and [Java 25 guide](android-java25.md) for
platform requirements.
