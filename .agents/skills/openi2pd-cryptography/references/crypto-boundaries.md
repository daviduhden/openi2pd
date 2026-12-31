<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd cryptography boundaries.
-->
# Cryptographic boundaries and review map

Use with `SKILL.md`. This is a static trust map, not an audit conclusion.

| Area | Files | Trust/validation rule | Tests |
|---|---|---|---|
| Randomness | `libi2pd/Random.*` | CSPRNG only; no fallback to time/rand | crypto tests |
| DH/AEAD framing | `Crypto.*`, `Crypto.h` | fallible X25519 generation, derived public key, all-zero shared-secret rejection, `Agree()` failure, no secret retention | `test-x25519-rfc7748`, `test-crypto-x25519-noise-elligator-mlkem-audit`, `test-aeadchacha20poly1305` |
| Hashing/MAC | `Crypto.*`, `Siphash.h` | exact lengths, no truncated acceptance | `test-crypto-*`, `test-siphash` |
| Signatures | `Signature.*`, `Identity.*`, `Ed25519.*` | algorithm/key-length binding from the `constexpr` size registry, unknown type fails closed, exact transcript, constant-time verify, no offline-key chaining; `Signer::Sign` returns `bool`, `SignVerified` verifies before publishing (CRY-236 closed statically) | `test-signature-*`, `test-eddsa`, `test-gost-sig`, `test-crypto-wire-validation`, `test-routerinfo-rsa-reject` |
| RSA/SU3 reseed | `Reseed.*`, `Identity.*` | verify by default, bounded certificate/key parsing, no unsigned install; `IdentityEx`/`PrivateKeys` default RSA DigestInfo and explicit `RawDigest` for SU3/hash paths; SU3 DSA-SHA1 hashes header+content with SHA-1, accepts only 1024-bit DSA cert keys, converts the 40-byte raw `r||s` signature to canonical DER and verifies the precomputed digest with `EVP_PKEY_verify` (SHA-1 md); provider refusal fails closed while RSA raw PKCS#1 and ECDSA/Ed25519 paths remain; certs in `certificates/reseed`, CRLs in `certificates/revocations` with legacy CRL path accepted and complete manifest comparison | `test-reseed-zip-bounds`, `test-su3-bounds`, `test-rsa-identity`, `tests/interop/Su3Exchange.java`, `tests/interop/su3-peer.cpp` |
| Blinding | `Blinding.*`, `Destination.*`, `LeaseSet.*` | b33 strictness, derivation binding, expiry/identity checks | `test-blinding-*` |
| Elligator/GOST | `Elligator.*`, `Gost.*` | exact encodings, no unsupported fallback | `test-elligator`, `test-gost-*`, `test-gost-hash-streaming`, `fuzz-base-blinding` |
| ECIES ratchet | `ECIESX25519AEADRatchetSession.*`, `Tag.h` | replay/tag budgets, NS/NSR validation before state change, single pending inbound NEXT_KEY with 128-consumed-tag floor and 30 s old-tagset expiry, first-tag promotion, key wiping | `test-eciesx25519-*`, `test-ratchet-tag-publication` |
| Secure containers / credentials | `SecureBytes.h`, `Identity.*`, `CryptoKey.*`, `daemon/I2PControlCredential.h` | full-capacity wipe and 16 MiB cap for `SecureBytes` owners; PBKDF2-HMAC-SHA256 credential artifact (not bcrypt), no secret logging, fail-closed malformed/ambiguous state | `test-secure-bytes`, `test-i2pcontrol-credential` |
| PQ | `PostQuantum.*`, `Identity.*`, transport negotiation | runtime provider probe, supported type only, fail closed | ML-KEM/PQ tests, provider matrix |
| Provider floors | `build/CMakeLists.txt`, `Crypto.*` | OpenSSL 3.0.2–4.0.x and LibreSSL 4.0+; `TLS_method()`; no removed pre-4.0 APIs | OpenSSL/LibreSSL manual lanes |
| Torrent comments/identity | `TorrentsComments.*` | labels are pseudonyms; do not claim authentication | `test-torrents-comments` |

## Fail-closed rules

- Unsupported critical algorithm/version: reject.
- Missing trust root/certificate: reject.
- Verification error: reject; do not retry with a weaker algorithm.
- Provider lacks PQ support: do not advertise PQ; use a supported path only.
- Invalid AEAD tag/signature: no plaintext/state release.
- Ambiguous key ownership: do not guess; return an error.

## Key and secret checklist

- Are keys generated only through the project CSPRNG?
- Is the private key copied into a longer-lived buffer unnecessarily?
- Is it wiped on success, failure and exception/early return?
- Is the key ever logged, formatted into an error or sent over IPC?
- Is the public key length checked against the algorithm?
- Is the signature scope the exact required transcript/domain?
- Is nonce/tag ownership unique per key and session?
- Is a ratchet advanced only after successful validation?

## Test preparation

Add a known-answer or malformed case for every changed acceptance boundary.
Prefer deterministic vectors with provenance. Do not derive expected output by
running the code under test locally. Use a specification or independently
generated reference vector.

CI lanes:

- Linux Clang/GCC build + CTest (`security`, `i2p`).
- OpenSSL and LibreSSL builds, including no-PQ behavior.
- ASan/UBSan and TSan for lifetime/concurrency changes.
- Fuzzers for DER, protocol bounds and torrent parsers.
- Android JNI only when the Android graph links the changed code.

No local crypto execution, key generation, test run, project scripts,
validators or compiler `-fsyntax-only` is allowed.
