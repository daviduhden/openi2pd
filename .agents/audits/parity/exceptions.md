<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity exceptions.
-->

# Architecture-specific items and justified exceptions

## Architecture-specific (not missing features)

| Area | Reason |
|---|---|
| In-JVM I2CP internal transport | openi2pd uses local sockets/IPC and separate worker processes; JVM in-process dispatch is not applicable |
| Bundled Java Apache HTTP client utilities | implementation detail of Java applications; native HTTP/proxy code has its own parser and hardening |
| jbigi/jcpuid JNI acceleration | JVM native acceleration; openi2pd uses OpenSSL/libcrypto and native C++23 |
| Java web console implementation | deliberately replaced by native TUI, typed daemon IPC, Android and CLI; administration capability, not browser technology, is the requirement |
| Android application absent from the Java source tree | external Java Android distribution; openi2pd Android is an independent native implementation |

## Preserved openi2pd advantages

- Strict process separation and capability-bounded IPC design, including
  OpenBSD pledge/unveil, Linux worker isolation and Windows restricted
  tokens/Job Objects.
- Native C++23 core with OpenSSL 3.x/4.x and LibreSSL support, bounded
  parsers, sanitizer and fuzzer coverage.
- Native ncursesw TUI, Android Java 25 application and typed administration
  without a browser console or runtime JVM.
- I2P-only BitTorrent with explicit storage-worker and SAF boundaries.

## Deliberate fail-closed choices

- Reply-key `0x12` remains fail-closed until a Java-compatible sender/KDF
  exists; do not invent a KDF or cleartext fallback.
- Unknown or dangerous configuration inputs fail closed rather than
  copying a legacy fail-open behavior.
- Unavailable cryptographic providers abort randomness-dependent identity
  or session publication; zero is not treated as a missing seed.
- The I2PControl password artifact (`PROP-2018`) uses a native versioned
  PBKDF2-HMAC-SHA256 format rather than Java `I2PControl.conf` bcrypt
  (`$2a$10$`) because OpenSSL and LibreSSL provide no bcrypt. It fails
  closed on malformed/ambiguous storage and locks further credential
  changes when an ambiguous replacement cannot be reconciled; a present
  artifact never falls back to legacy plaintext.
- Address-book HTTPS subscriptions (`PROP-2040`) enforce verified TLS
  1.2+ with bounded system/optional operator anchors, SNI/hostname checks
  and at most five I2P-only redirects without downgrade. Java 2.14.1
  itself does not perform verified `.i2p` HTTPS; local behavior is
  deliberately stricter and fails closed on unsafe anchors or downgrade.
  CRLs are not processed for subscription TLS peers.
- Streaming access-list and blacklist denials (`PROP-2062`) are silent
  before counters even when `limitAction` is `reset` or HTTP, avoiding
  confirmation responses to denied peers.

Add new exceptions only with a concrete security, interoperability or
architectural justification and update `data/features.tsv`.
