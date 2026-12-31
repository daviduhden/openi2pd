---
name: openi2pd-cryptography
description: Use when changing or reviewing openi2pd cryptographic primitives, identities, signatures, blinding, ratchets, post-quantum selection, randomness, reseed verification or OpenSSL 4.x/LibreSSL provider floors, excluding wire-parity claims owned by i2p-interop.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd cryptography

For desktop [PGP/MIME](../../../docs/architecture/mail.md#optional-openpgp-provider)
separate agent authority, local mailbox identity, certificate validity,
public fingerprint selection, key trust and the unsigned outer headers.
Follow `mail/OpenPgp.h` through `OpenPgpWorker.cpp` to `GpgmeProvider.cpp`.
Inspect the runtime engine as well as GPGME before relying on offline
lookup or public-only import. Never use a raw engine diagnostic in the
terminal or artifact. Keep `--openpgp` optional, GPGME out of router
targets and synthetic homes out of artifacts. Confirm the full recipient
plan including blind copies before SMTP, reject plaintext fallback and
preserve the no-private-export contract.

Compare the GPGME development package, runtime SONAME, patch provenance
and GnuPG version independently. Use the vendor backport opt-in only
with matching distribution evidence. An upstream `pkg-config` version
alone cannot prove patch status. Check the [Debian profiles](../../../docs/packaging/DEBIAN.md#optional-build-profiles)
and both provider reports after changing either dependency.

The optional desktop OTR provider in `irc/Otr.cpp` needs a supported
distribution build of libotr 4.1.1 or later in the 4.x series and
libgcrypt. Keep its process-wide setup and allocator hooks outside the
router, Android and the TUI controller. Serialize all sessions on the
provider owner thread. Separate the profile by account, exact I2P target
and port. Require explicit creation and independent comparison of public
fingerprints. Never infer trust from a nickname. Check forced encryption
after a failed send, key change, disconnect and fragmented input.
An interrupted fragment chain must be discarded. Bind trust and session
actions to the selected query, account, network and current fingerprint.
Keep the explicit F8 review and freeze private operations while a nick
change is outstanding. OTRv3 SMP uses libotr's public initiate/respond/abort
API only; secrets are 1..256 UTF-8 bytes, never persist or log, are cleansed
from owned buffers and prompts, and completion persists verification only
when the current active fingerprint still matches. Answering a peer question
proves our identity but does not authenticate the peer; never copy or show
the incoming question text. Local abort, timeout, protocol errors and terminal
events emit `SMP_ABORT` where needed and call `otrl_sm_state_free` so secret
MPIs do not persist. Repeat leak checks with the actual distribution
provider. Use only its public cleanup API, even when source review
suggests a provider-side allocation needs investigation.
Review [provider constraints](../../../docs/architecture/otr.md) and
`tests/test-irc-otr.cpp` against the distro's public headers. A provider
round trip gives no evidence about other IRC clients. Capture every
libotr `Poll()`-generated frame per peer, validate/fragment it through the
same bounded path, queue it for `Session::Tick`, and fail closed on poll
corruption; allow OTR after a confirmed nickname change only while keeping
the same active-fingerprint policy. PGP/MIME signature, control and
ciphertext leaves are structurally validated but never exported as user
attachments; wipe decrypted Windows cancellation output and apply full
metadata/body/attachment/protected-wire `Message::Wipe` plus move-only
submission cleansing on every path. RFC 2231 display labels stay
display-only with contiguous homogeneous continuations; reject display-
unsafe controls, bidi, U+2065 and leading zero-width units.

When adapting garlic envelopes, select the wrapper from the recipient's
published key type. Clear temporary key and envelope material on every
return and exception. Keep one-time wrapping distinct from reply-key
advertisement and tag registration.

## Activate when

Use this skill for key handling, signature verification, AEAD/ratchet state,
identity encoding, blinding, post-quantum negotiation, reseed trust or any
change that can affect confidentiality, authenticity or key lifetime. Combine
it with `openi2pd-i2p-interop` for wire behavior and
`openi2pd-memory-security` for untrusted input or lifetime review.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Cryptographic weakening
is never an acceptable workaround.

## Inspect first

- The primitive wrapper and the exact OpenSSL/LibreSSL API used.
- All callers that make trust decisions: signature verification, AEAD open,
  key derivation, reseed, identity parsing and PQ negotiation.
- Key/certificate length checks, algorithm identifiers and failure paths.
- The current crypto and identity rows in
  [`../../../.agents/audits/interoperability/INTEROPERABILITY.md`](../../../.agents/audits/interoperability/INTEROPERABILITY.md) and
  [`../../../.agents/audits/feature-parity/FEATURE-PARITY.md`](../../../.agents/audits/feature-parity/FEATURE-PARITY.md).
- The threat model at
  [`../../../docs/security/threat-model.md`](../../../docs/security/threat-model.md).

## Reference sources

- [`../../../docs/security/threat-model.md`](../../../docs/security/threat-model.md)
  — assets, adversaries and key-flow constraints.
- [`../../../docs/security/memory-safety-2026.md`](../../../docs/security/memory-safety-2026.md)
  — crypto/ratchet findings and residual risks.
- [`../../../.agents/audits/interoperability/INTEROPERABILITY.md`](../../../.agents/audits/interoperability/INTEROPERABILITY.md) —
  Java cryptographic behavior and known divergences.
- [`references/crypto-boundaries.md`](references/crypto-boundaries.md) — key
  surfaces, fail-closed rules and test map.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. key/certificate parsing and length assumptions;
2. every verify/decrypt success path and its fallback behavior;
3. algorithm/version negotiation and provider capability checks;
4. secret lifetime, copying and wiping;
5. test vectors, fuzzers and Java references already present.

Do not let a reconnaissance agent run a crypto test, generate a vector by
executing project code, or inspect a real private key.

## Parallel implementation

- Split by independent primitive family (signature, ratchet, blinding, reseed,
  PQ) but not by editing the same shared key/identity type concurrently.
- One owner updates the Java compatibility row and test vectors for a change.
- Shared interfaces such as `CryptoKey`, `Identity`, `Signature` and
  `ECIESX25519AEADRatchetSession` require coordinator review.
- Keep a security regression alongside the fix; do not defer it to a later
  “audit” task.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to key ownership, authentication failures and wire-size invariants.

- Use the existing OpenSSL/LibreSSL wrappers and project primitives; do not
  invent a bespoke construction or hand-rolled constant-time code.
- Fail closed for unsupported algorithms, malformed keys, failed verification,
  missing PQ support and missing trust roots. No “best effort” acceptance.
- For Streaming, verify an explicitly signed packet before acting on
  its ACK, FROM, transient verifier, MTU or delay. Preserve the original
  signature bytes on all exits. Keep authenticated unsigned ratchet
  delivery separate. Compare the initial SYN, retransmission and ordinary
  packets in `test-streaming-destination-packets`.
- Validate exact key, signature, nonce and tag lengths before use.
- Preserve domain separation, transcript binding, replay windows and nonce
  ownership. Never reuse a key/nonce or advance a ratchet before validation.
- Gate post-quantum advertisement on an actual runtime provider probe; do not
  advertise a type that cannot be used.
- Verify SU3 (RSA/ECDSA/Ed25519/DSA-SHA1) reseed paths by default; no
  unauthenticated reseed fallback or provider downgrade.
- Wipe secrets with existing helpers and never log key material or plaintext.
- Document a deliberate incompatibility; do not silently normalize it.

## Windows optional providers

Windows OTR requires a dynamic same-toolchain libotr/libgcrypt provider
matching the client's UCRT runtime; static provider linking and mixed CRT
families are unsupported. The current CMake discovery does not inspect
import-table linkage or CRT family, so packaging must verify it before
shipping. Profiles use the shared protected-DACL backend with
`.openi2pd.lock`. Windows OpenPGP discovers GPGME 2.3.1+ and currently
runs the offline/no-pinentry provider inside standalone `i2pd-mail` (not a
separate helper process); keep that residual isolation difference explicit
and never claim POSIX helper parity until a reviewed Windows helper exists.
Missing providers fail closed without plaintext fallback.

## Known issues and decisions

For CRY-4501, check static NTCP2 and SSU2 agreement against the exact
verified pair used for the public key. Each shared-key operation needs
its own context. Keep the same HKDF input range (up to `INT_MAX`) on
legacy and fetched paths. Inspect RAII cleanup on failure, including a
single valid output in the 256-byte pair generators. Follow fixed-key
retry ownership through `RouterContext.cpp`. A staged replacement must
belong to the same file and retain its verified pair. Check lost replies,
competing requests, pending-byte erasure and reload in the two router
context fixtures. No provider failure authorizes a weaker algorithm.

Trace destination keys from `ClassifyPrivateInput` through
`LoadPersisted`, `CreateDecryptor` and the signed local LeaseSet.
Check the full pair with the selected provider. Only a proven absent
leaf allows creation. For `GenerateCryptoKeyPairInto` exercise short
spans, rejected types and canary bytes beyond each output. Preserve
the padded legacy type 4 layout without widening a compact destination.
Pin the entire key generation through LeaseSet creation. A renewed
offline signer can have the same public identity as its predecessor.
For ephemeral idle replacement check every section before registry
publication and keep offline grants out of that path.

Compare both reseed manifests before publishing parsed anchors or
revocations. Parse the same bytes that were digested. Two matching
observations cannot prove atomic deployment by an external writer.
Keep trust directory replacement under operator control.

Pin a single `GetPrivateKeysSnapshot()` from packet sizing through
serialization and signing. A newer offline delegation must keep the
destination and decryption key, verify the authorization and prove the
transient private key by signing and verifying a local challenge. An
encrypted LeaseSet also needs the current blinded daily signer. Preserve
the public object for borrowed identity references. Bind expiry to the
actual signed LeaseSet so a new signer cannot extend an older record.
Check both the stale reader and pending rebuild after Stop in
`test-clientcontext-registry`.

HybridExchange checks a damaged copy before accepting each original
record. On a reference upgrade verify ChaChaPolyCipherState advances
its receive nonce only after authentication. This test adapter behavior
does not authorize retries in live transports.

Require the result of the current RouterInfo signature at startup
for local and delegated keys. A previous successful signature cannot
authorize a new snapshot. Test rejection before writer admission and
check storage completion independently.

Check ReadRouterKeyFile and RouterContext::Load together. Only a
missing identity with no remaining descriptor or transport keys can
enter fresh generation. Test short and trailing data, links, provider
failure and inconsistent public halves before allowing legacy migration.
The delegated signer must keep its own restricted provisioning path.

Local family publication requires a freshly loaded, unique current
self-signed P-256 certificate, exact subject and issuer and a matching
installed key. Unknown remote families are tolerated by VerifyFamily,
so that call alone cannot authorize membership. Stage both properties
and atomically replace the complete signed RouterInfo. Keep the missing
key, duplicate anchor, stale selection and leave cases in test-su3-bounds.
For saved membership compare the installed private pair to the current
certificate and require its pinned DER digest before the family signature.
Reissuing a certificate with the same key must still block enrollment.
Do not treat the saved name or the cached RouterInfo as an authorization.

- For `privsep.routersigner`, preserve the Ed25519/X25519 file split.
  The core reads the 391-byte identity and X25519 secret. The Linux
  worker reads that identity and the final Ed25519 seed, closes the
  provisioning descriptor before acknowledging and validates each
  unsigned RouterInfo against its pinned identity before signing.
  Keep independent verification in LocalRouterInfo. Provision SSU2
  explicitly with ConfigureRouterSignerSSU2. Reconstruct the fixed
  prologue on both sides from SSU2SignatureInput::Purpose. Check
  Bob's local identity for his refusals and require distinct remote
  identities for the other roles. Never delegate a caller-supplied
  domain, token or generic signing request. A common bootstrap
  descriptor and data root still imply filesystem access to both
  secrets. Exercise test-router-storage with real worker execution.
  Review every SSU2 send site through SignControl. Delegate IPC from
  the bounded signing pool, retire that pool before the server executor,
  and recheck session identity and endpoint when the reply arrives.
  Include accepted and rejected roles in test-ssu2-control-plane and a
  false signer with valid local keys in test-routercontext-update-race.
  Compare CharlieTest with IsSSU2OutOfSessionVersionAccepted. Charlie
  signs Alice's original PeerTest fields, including version 2, 3 or 4.
  Rewriting the version invalidates her transcript. Keep locally
  generated AliceTest and relay signatures restricted to version 2.

OpenSSL 4.1 uses ASN1_STRING_get_length and ASN1_STRING_set1_string.
Review fixture writers alongside library readers and retain the
LibreSSL and pre-4.1 branch without suppressing deprecations.

- OpenSSL 4 deprecates both X.509 clock comparison entry points.
  Route CRL and local listener validity through `X509TimeWindow`.
  Preserve second-resolution UTC syntax, accept equality only at
  the start, and reject the ASN.1 comparison error value (-2)
  explicitly. `test-su3-bounds` fixes the comparison instant.

- Hybrid diagnostics consume only the signed local RouterInfo snapshot.
  NTCP2 records the strongest parsed version and SSU2 retains the
  preference mask. Keep IPv4 and IPv6 MTU thresholds distinct and
  avoid invoking a fresh provider operation on each display refresh.

- Derive TrustInventory from the final family registry and the CRL-filtered
  reseed map. Compare the same certificate across both purposes and test
  before, inside and after the date window. Date alerts describe the load
  instant, never grant permission. Keep the aggregate TRUST view separate
  from TUI fingerprint pages. Never publish subjects or paths.
- For SU3 ECDSA check the exact named curve and half-width
  (32/48/66 bytes). Verify the existing digest once. Remove temporary
  deny lists between successive configuration passes in fixtures.
- For SU3 DSA-SHA1, hash the complete header plus content with SHA-1,
  require a 1024-bit DSA certificate key, convert the 40-byte raw
  `r||s` signature (20-byte halves) to canonical DER, and call
  `EVP_PKEY_verify` with the SHA-1 signature MD over the precomputed
  digest. If the provider cannot perform DSA/SHA-1 verification, fail
  closed. Preserve the RSA raw PKCS#1 and Ed25519/RedDSA digest-verify
  paths. Exercise acceptance, content/signature mutation, wrong-key and
  double-hash rejection in `test-reseed-zip-bounds`; the Java 2.14.1
  `SU3File.write`/`verifyAndMigrate` and native `su3-peer` fixtures
  (`tests/interop/Su3Exchange.java`, `su3-peer.cpp`) cover DSA-SHA1
  alongside P-256/P-384/P-521.
- Match the full SU3 signer to one subject CN. Check a distinct
  issuer, conflicting subjects, and the issuer plus serial on local
  deny lists. Keep RSA verification in raw PKCS#1 mode for Java.
- Feed ZIP parsing only the verified SU3 content. Seeking back in the
  envelope leaves signature bytes visible to truncated ZIP headers
  and descriptor scans. A valid signature over a four-byte local ZIP
  marker must report a truncated header independently of its value.

- Compare the SU3 reader before and after configuration finalization.
  A rejected legacy option must never bypass authentication in a
  stand-alone reader. Parse, verify and extract the same bounded input
  snapshot. Test the signature outcome separately from ZIP acceptance.

Treat provider key generation and private export as separate fallible
operations. Check each half before publication. A valid public key
cannot establish successful export of its private scalar.

- Receive-tag generation and map publication are a distinct transaction from
  symmetric-key caching. Stage the chain/index until insertion succeeds and
  cleanse the staged value. Preserve existing exhaustion/collision semantics;
  capacity eviction is separate. ElGamal confirmations prepare the complete
  one-time-tag list before live splice so failed retries cannot repeat a prefix.
  Exercise first/later allocation faults and an uninterrupted generation control.

- Ratchet key derivation and intermediate-key admission form one exception
  transaction: stage chain/index/cache, finish allocations, then transfer nodes
  and publish output. Cleanse scratch secrets on every exit and compare failed
  retry against uninterrupted derivation. A void HKDF wrapper's ordinary
  provider failure is separate from this exception guarantee.

- ECIES checks both the coordinate-to-key digest and plaintext-integrity
  digest before cipher use or output publication. Preserve its existing
  decrypt-failure contract (output unchanged), which differs from ElGamal's
  cleared output. Keep tamper and overlapping-envelope controls together;
  ordinary positive/negative controls do not inject digest-provider failure.


- ElGamal failure review includes table-based Montgomery exponentiation,
  fallback exponentiation and SHA-256, not only the final modular product.
  Stage decrypted plaintext until integrity succeeds, cleanse private BN_CTX
  intermediates before ending the frame, and preserve input/output aliasing.
  Fixed-output failure clearing requires the documented writable extent;
  deterministic malformed-input controls do not inject provider failures.


- EC point predicates can return an error distinct from false. Require
  the documented success value, then gate signature comparison on every
  arithmetic result. Review point construction, verification and dormant
  recovery together; preserve RFC 7091 zero-digest normalization and the
  existing recovery coordinate limitation in deterministic controls.

- Trace copied private scalars through both provider branches: a successful
  key-builder copy does not cleanse its caller-owned BIGNUM. Use clear-free
  cleanup for private keys and secret-dependent signing intermediates while
  preserving ordinary cleanup for public verification values.
- GOST signing stages both output components until all arithmetic succeeds.
  Distinguish a successful zero nonce (bounded retry) from RNG failure
  (abort). Cleanse nonce/context intermediates before ending the BN frame;
  review missing outputs and input/output aliases without erasing inputs.
  Existing vector controls do not inject allocator or provider failures.

- Compatibility signing's challenge becomes secret-dependent after scalar
  multiplication, even though its final signature is public. Give challenge
  and private scalar clear-free owners across every arithmetic failure;
  retain ordinary cleanup for verification's genuinely public challenge.
  Scope negative source guards to Sign so they do not reject Verify.

- Signature constructor lengths are protocol geometry, not trusted buffer
  capacities. Validate ECDSA curve/coordinate pairs and RSA modulus widths
  before allocation, narrowing or failure clearing. Invalid parameters grant
  no writable extent; keep tiny-buffer negative controls in both backends.
- A checked point recovery helper changes every caller's failure contract,
  including backend initialization. Decode into owned coordinates and check
  each arithmetic result before use; balance context frames on every return.
  Point copies must not retain partial coordinates on allocation failure.
  These boundaries do not establish allocation safety for backend constant
  setup, table initialization or Sum/Double/MulB.

- Ed25519 compatibility must compare the supplied public key again after
  the historical bit-253 scalar adjustment. An arbitrary mismatch is not
  evidence of a legacy key. Publish only an IsValid signer; reject invalid
  online serialized pairs and retain modern/RFC plus genuine historical
  controls. Ed25519ph needs a provider key and must not report a legacy-only
  fallback as ready. Use the checked signing path below for publication.
- Private-key expansion returns checked success. Digest failure clears all
  64 output bytes and must abort both compatibility signing and private-key
  blinding; never clamp an unavailable digest into a usable scalar. Keep
  every caller synchronized with that fallible API.
- Public-point encoding also returns checked success and clears failed
  output. Normalize must validate context/coordinates and all allocation,
  inversion and multiplication outcomes before encoding. Compatibility and
  RedDSA constructors publish readiness only after encoding; key factories
  and random-key wrappers must honor it. MulB/Sum/Dbl allocation handling
  remains outside that guarantee.
- When adding an override in a signature family, review all sibling methods
  and both provider branches. Mixed annotations can produce one diagnostic
  per translation unit. Use compile-time bounded int components/digests at
  OpenSSL length boundaries; preserve size_t for buffer-capacity APIs.

- Retry payload grammar must validate before changing version-bound crypto
  state as well as before inserting its token. The first DateTime block
  alone cannot authorize a malformed or forbidden trailing block; test a
  valid prefix followed by each disallowed block in the Retry state.

- Retry header unmasking is not payload validation. Publish its outgoing
  token only after AEAD, full block validation and termination handling;
  rejecting a packet must leave the token cache unchanged. Audit NewToken,
  HolePunch and RelayResponse update sites with their own enclosing payload
  and signature checks rather than treating every token field alike.

- Inspect nested framing randomness before publishing tunnel correlation,
  not only explicit key/tag fills. Complete wrapping first, cleanse both
  secrets on every exit, and retire an unsent attempt by identity outside
  its correlation lock when construction throws.
- Handshake resend buffers are transactional output. Revoke them before
  provider work in local builders, but preserve the previous valid attempt
  when unauthenticated input is rejected. A validated Retry/version change
  retires old wire state before initializing its replacement.
- Router key candidates must be cleansed if entropy or persistence fails.
  Supported identity generation failures must not retry another algorithm;
  keep explicitly requested legacy types separate from failure handling.
- A checked provider wrapper is insufficient if its caller ignores status.
  Review Tag::Randomize and key-generation consumers as well as RAND calls;
  never submit a zeroed failure buffer as a new lookup identity.

- GetRngSeed publishes a 32-bit provider result, including zero, or throws
  on provider failure. Never replace failed randomness with clocks or a
  fixed value. Its per-call constrained byte-source adapter permits
  deterministic boundary/failure tests without changing global providers.
  Review constructor and executor exception boundaries when adding callers:
  global initialization can terminate before main, and this API does not
  promise graceful recovery. Provider-diversity tests must allow legitimate
  32-bit collisions instead of requiring every sample to be unique.
- Random.h owns checked byte filling for callers that abort by exception:
  FillRandomBytes handles the provider's signed byte-count bound and skips
  empty spans, cleansing the entire destination before propagating provider
  failure. Its per-call source seam tests partial writes without modifying
  global providers. RandomUInt32 propagates failure rather than returning
  zero; otherwise RandomBelow can spin forever rejecting a failed word for
  a non-power-of-two bound. Keep valid zero and failure as separate cases,
  and test both rejection sampling and first-attempt failure propagation.

- Secret-cleansing source contracts must follow the owning RAII deleter
  when a raw BN_clear_free call is removed. Pin both the secret BIGNUM
  owner type and its BN_clear_free construction rather than requiring a
  legacy manual-free spelling or accepting an unrelated deleter elsewhere.

- Ed25519 compatibility signing reduces all 64 SHA-512 nonce bytes modulo
  L before encoding the 32-byte scalar consumed by MulB. Truncation can
  produce valid signatures but fails RFC 8032 deterministic vectors and
  differs from provider signing. Keep the strict vector comparison for
  direct and compatibility calls, including overlapping message/output.
  This correction changes historical compatibility signatures for the same
  key/message, while preserving R/S encoding and verification compatibility.
  SignRedDSA already uses full-width reduction; do not replace its random
  nonce transcript with Ed25519's deterministic transcript.
  Both nonce reductions set BN_FLG_CONSTTIME to request the library's
  protected division path. This mitigation does not establish constant-time
  signing: the complete fallback scalar/point timing surface still needs
  review across OpenSSL and LibreSSL and independent timing validation.

- Ed25519 key and signature lengths are namespace-scoped constants in
  `i2p::crypto`, not preprocessor macros. Tests outside that namespace must
  qualify array extents unless a local using declaration supplies lookup.
  A failed extent can cascade into undeclared output buffers; fix the
  first constant lookup without changing buffer sizes or weakening the
  negative crypto assertions. A sanitizer compile failure supplies no
  runtime evidence for the skipped regressions.

- Pending ratchet reply correlation borrows its receive tagset; the inbound
  tag map retains the session through that tagset. Making both edges strong
  creates a session/tagset cycle even after destination teardown. Lock weak
  references before use, retain successful locks outside the pending mutex,
  and preserve inbound authority plus lost-reply promotion regressions.
  The teardown regression is not attribution of historical RT-031 leaks.

- Family certificate loading has a related filename-count pitfall: count
  successful map insertions, not attempted files. Do not copy reseed map
  replacement into Families without invalidating RouterInfo's cached
  FamilyID values; ID reuse could associate a router with another family.
  Family trust revocation needs a coordinated identity/cache design.

- Reseeder trust reload revokes the previous map before reading the
  directory and publishes a fresh map of usable signer identities.
  Malformed files do not count, and an unreadable directory must not
  preserve removed anchors. Load/import remain serialized by the owner;
  do not claim concurrent map replacement. NetDb normally constructs a
  new Reseeder for each job, so distinguish repeated explicit reload
  behavior from process-wide trust retention when documenting findings.

- RedDSA signing checks both SHA-512 transcripts and their exact lengths,
  nonce generation, scalar decoding/reduction and scalar arithmetic before
  committing a signature. Scoped cleanup wipes nonce/digest buffers and
  clear-frees all scalar intermediates; failure zeroes the output without
  clobbering an overlapping message before hashing finishes. Preserve positive
  and overlapping-buffer controls alongside missing-input regressions.
  This wrapper does not make shared MulB/Sum/Dbl or early initialization
  allocator-failure safe: those unchecked point-arithmetic seams require a
  separate fallible-interface refactor and provider/allocation fault tests.

- Reference digest helpers should return fixed-size arrays for their
  algorithm. The EdDSA fixture formerly passed a 32-byte output to SHA-512
  and then to the 64-byte scalar decoder. Review both provider writes and
  verifier reads when an ASan address lies near an adjacent stack object;
  that object need not own the undersized buffer. Keep cross-platform
  assertions open until CI reruns the corrected fixture.

- Destination lookup reply keys/tags and publication tokens must check
  `RAND_bytes` before registration or transmission. Lookup failure returns
  through the existing completion path; publication failure schedules its
  existing retry. Cleanse the temporary reply key on every exit, including
  provider failure. When changing callback captures in the same scope,
  reuse one weak owner declaration to avoid duplicate local declarations.
- OpenSSL `BN_CTX_get()` is valid only inside a `BN_CTX_start()`/`BN_CTX_end()`
  frame. The GOST RFC 7091 edge-case fixture omitted that frame and failed on
  OpenBSD/LibreSSL; repository-wide search found no other direct test-side
  `BN_CTX_get()` users. Keep temporary BIGNUM frames balanced before freeing
  their context (`TF-057`, pending manual CI).
- `Tag`/`IdentHash` expose only a const `data()`, while OpenSSL
  `SHA256`/`SHA1`/`SHA512` write through their third argument. Hash into a
  mutable array (or pass the object, whose non-const conversion exists) and
  compare with `std::memcmp`; `actual.data()` is ill-formed (CE-070).
- RouterInfo and LS1 carry exactly one signature whose length is the
  identity's. An offline/transient signer of another type must be refused,
  not written into a slot sized for the primary key (RT-022).

- An all-zero X25519 scalar is rejected by the constructor and
  `SetPrivateKey`; it is not a secret. `CreateECIESX25519AEADRatchetRandomKeys`
  wipes every non-null output buffer when it fails, so tests must pass scratch
  buffers or they silently build a key from zeros.
- A router-N ratchet payload is AEAD-protected: a test that inspects inner
  blocks must mirror `RouterIncomingRatchetSession` (InitNoiseNState, MixHash
  of the ephemeral key, MixKey of the X25519 agreement, Decrypt) before
  parsing. Parsing ciphertext as `[type][size]` headers cannot be valid.

- Signing-key wire sizes are one compile-time table in `Identity.cpp`
  (`public/private/signature`); unknown types return `false`, and callers keep
  their documented fallback. RSA-4096 excess signing data is bounded.
- `PrivateKeys::FromBuffer` uses a `ScopeExit` reset guard and dismisses it only
  on final success. Do not chain an already-offline signing key.
- `SecureBytes` owns `PrivateKeys` signing/offline key bytes,
  `B33OfflineKeys`, `LocalEncryptionKey::priv`, `Destination` LeaseSet
  secret and streaming blinding auth secrets. It cleanses the full
  allocated capacity on destruction, clear, assignment, resize/shrink,
  reallocation and move (including failure paths), keeps bytes beyond
  `size()` zero, copies on move and cleanses the source capacity, caps
  capacity at 16 MiB and gives the strong exception guarantee. `swap`
  exchanges ownership without cleansing; do not add implicit vector/string
  conversions. Callers must bound inputs before conversion and scrub their
  own temporary views/outputs. Residual secret copies in `std::string`/
  `std::vector` APIs (compatibility `ParseLeaseSetSecretOption`, I2CP
  blinding info/secret vectors, config/auth strings) remain outside the
  full-capacity guarantee and must be migrated or reported honestly.
- LeaseSet2 DH/PSK producer and reader paths use scoped cleansing for
  `authInput`, HKDF `okm`, and the producer's `authSalt`. This does not make
  all compatibility copies or serialized buffers capacity-safe; review
  every early return when extending these paths and keep CRY-237 residuals
  explicit rather than claiming complete secret-container coverage.
- The current published validation run reported an EdDSA verifier stack
  underflow with unsymbolized frames. Preserve it as unresolved until exact
  symbols identify the read; valid-signature verification is a positive
  control and must remain covered under ASan.
- Supported crypto floors are OpenSSL 3.0.2–4.0.x and LibreSSL 4.0+ with
  `TLS_method()`; CMake enforces only the **lower** floor (3.0.2 / 4.0), so
  "–4.0.x" is a support statement, not a configure guard. The probe cache is
  checked against `I2PD_OPENSSL_EXPECT`/`I2PD_OPENSSL_EXPECT_VERSION`.
  Probe invalidation uses the actual link/compiler/configuration inputs;
  see `build/cmake/OpenSSLProbeStamp.cmake` and the build Skill rather than
  assuming header/version identity proves the selected libraries. PQ publication/selection stays
  runtime-gated by the real provider round trip.
- HKDF prefers `EVP_KDF_fetch("HKDF")` with `OSSL_KDF_PARAM_*` when the CMake
  probe succeeds and keeps the `EVP_PKEY_HKDF` bridge for LibreSSL. Preserve
  the exact expand-only PRK derivation for zero-length keys.
- CMake stamps all `I2PD_HAVE_*` probe answers with the selected backend and
  runs one linked modern-API probe; reusing a build directory across
  OpenSSL/LibreSSL or prefixes must clear stale answers. Both reseed hostname
  setters are probed and a backend without either fails configure.
- SipHash provider output is pinned to 16 bytes with `OSSL_MAC_PARAM_SIZE`;
  the capability probe must sign, not only create a key. ML-KEM availability
  requires a real encapsulate/decapsulate round trip. `InitCrypto` returns
  false and the daemon refuses to start when a required provider algorithm
  (including Ed25519) is absent.
- ECIES/ElGamal encryptors return failure and cleanse key/IV/plaintext buffers.
  DSA/ECDSA DER buffers are sized by `i2d_*`; RSA rejects a modulus that does
  not fill the wire field. Reserved EC LeaseSet2 types (1/2/3) are never
  selectable and hybrid types require `IsMLKEMSupported`.
- Production signing uses `SignVerified` with exact spans. Raw suite
  `Sign` remains a compatibility primitive and cannot authorize publication.
  Check failure through the outer packet builder and any pending reply
  registration. An overlapping signature field must remain unchanged
  until verification succeeds. Match the authority to the actual record,
  including transient and blinded outer keys. This adds one verification
  per signature and reconstructs transient verifiers per use. Measure the
  cost under load before considering any generation-bound cache.
  `test-signature-identity-hardening` includes partial provider output,
  expired authorization and mismatched field widths.
- The I2PControl certificate/key pair is verified before use and TLS
  contexts set an explicit 1.2 floor. The I2PControl administrative
  password now uses the native
  `openi2pd-i2pcontrol-v1 pbkdf2-hmac-sha256 <iterations> <salt> <key>`
  artifact (`daemon/I2PControlCredential.h`): PBKDF2-HMAC-SHA256 with a
  fresh 16-byte CSPRNG salt, 32-byte key, canonical lowercase hex,
  100000..2000000 iterations (default 600000), bounded UTF-8 password
  without controls and constant-time derived-key comparison. It is not
  Java bcrypt and must not silently accept or emit `$2a$10$`. A present
  artifact is authoritative; legacy `i2pcontrol.password` is migration
  input only while it is absent and is cleansed. Never log the password,
  derived key, salt operands or encoded artifact; cleanse encoded and
  delegated read buffers. An ambiguous failed replacement locks
  authentication and further password changes.
- Address-book subscription HTTPS must use TLS 1.2 or newer, `verify_peer`,
  SNI and the probed DNS-name hostname setter, system trust plus bounded
  operator anchors under `certificates/ssl` (`.crt`/`.pem`/`.cer`/`.der`,
  regular non-symlink, valid time window, bounded file/entry/total bytes,
  DER SHA-256 deduplicated). Invalid or unsafe anchor entries fail closed.
  Redirects are capped at five I2P-only hops, reject HTTPS-to-HTTP
  downgrade, fragments and controls, and never move metadata/validators
  from the original source identity. These are policy boundaries, not
  proof of live TLS/provider behavior.
- NSR timer lifecycle, provider PQ transcripts, Java type-8/blinding/NTCP2
  `pq` vectors, restricted-provider lanes, LibreSSL/OpenSSL 4 builds and
  ASan/UBSan/TSan crypto runs remain pending manual CI. `test-x25519-rfc7748`
  is the mandatory provider-independent X25519 KAT.

- SSU2 PQ version fallback must survive a zero-token version-rejection Retry:
  reset Noise/KEM/ephemeral state and request a fresh token; otherwise the
  downgrade path is unreachable. NTCP2's hybrid Noise names are
  `..._25519+MLKEM{512,768,1024}_...` (SSU2 uses `XKhfschaobfse`); a mix-up is
  silent, so keep the name/KDF guards.

- Ratchet New Session Reply splits are pending, not overwriting: keep up to
  eight `(receiveTagset, sendTagset)` pairs and promote the outbound split when
  the matching inbound tagset first consumes a tag (Java `firstTagConsumed`).
  A delayed NSR must never rewind an established tagset. Tag exhaustion marks
  the session send-exhausted but readable; the next send opens a new NS.
- Inbound ratchet NEXT_KEY has a single pending next tagset: reject a
  second pending key within 30 monotonic seconds of its receive timestamp
  (missing, zero, same-second or backward timestamps reject); after 30
  seconds a fully validated older pending tagset may be replaced with
  validate-before-mutate publication. Require at least 128 consumed tags on
  the current inbound ES tagset, publish the pending pointer before
  generating its tags. Stop reverse announcements at the first
  authenticated tag or after the initial wrap and 128 retries, whichever
  comes first. Java 2.14.1 `getReverseSendKey` compares before increment.
  Keep the pending set for late authenticated promotion. Charge only
  after a completed wrap. Retire a failed packet’s exact delivery token
  even on exceptions. Check uniqueness across NS, NSR and established
  sessions under the same lock, and check expiry at ACK time. Clear the
  pending receive timestamp on promotion, reset and termination. Shorten
  the superseded tagset to 30 seconds with monotonic expiry that never
  extends; keep out-of-order old tags decryptable until then. Promote the
  matching pending NSR send split and confirm NSR delivery tokens on first
  tag, and drop both sets on termination/expiry/cleanup. Keep the separate
  8-split/180-second reply-tagset cap and 128-entry ACK-request map.
- New Session Reply allows only DateTime/Garlic/Options/Padding; Termination,
  NEXT_KEY, SessionID, ACK and unknown blocks are rejected before side effects.
  `crypto.ratchet.inboundTags` is capped at 320; the anonymous one-time NS
  path is gone (router-N is `32+payload+16`).
- Address-book subscription actions are signed protocol commands under I2P
  Proposal 112, not trusted merely because a feed URL owns the entry. The
  current native path validates trimmed/lower-case `name=dest` canonical
  preimages with sorted properties, verifies `sig`/`oldsig` and stages signed
  commands in the explicit local review queue instead of auto-applying them.
  Retain cross-feed origin checks and tombstones; signed-feed Java corpus and
  live validation remain pending.
- X25519 key generation is fallible end-to-end: never persist, publish or pool
  an all-zero private/public pair; `X25519Keys` is non-copyable and derives the
  public key. Ed25519 secret scalars and nonces use `BN_clear_free`, the
  hand-rolled verifier rejects `S >= L`, and off-curve decoding fails closed.
- ML-KEM availability requires a real round trip on every backend (including
  LibreSSL); hybrid Noise initialisers return bool. An SSU2 Retry authenticated
  only with the public intro key may not change version unless the signed
  RouterInfo advertises that exact maximum; NTCP2 never randomly downgrades a
  PQ peer.
- Keep `HKDFContext` noncopyable. Tag generation uses a per-thread
  instance (`GetThreadLocalHKDFContext()`). Probe both initialization
  modes in sequence on the same helper. Run the restricted OpenSSL
  provider case in a fresh process before the once-only cache is set.
- Tunnel build-record encryption is fallible: no ephemeral key, a failed X25519
  agreement or an AEAD error must cleanse the shared secret, zero the whole
  record and fail the build. Never publish a record whose key material was
  produced by a partially failed operation.


- OpenSSL 4 deprecates `X509_NAME_get_text_by_NID`. Use the bounded
  `i2p::crypto::GetX509NameTextByNID` helper (index/entry/`ASN1_STRING_to_UTF8`)
  instead; it preserves the common-name contract, NUL-terminates and rejects
  conversion failure. Do not reintroduce the deprecated call in Family/Reseed.


- On OpenSSL 4/LibreSSL, `X509_NAME_get_entry` and
  `X509_NAME_ENTRY_get_data` return const pointers. Keep the bounded
  `GetX509NameTextByNID` helper const-correct; `ASN1_STRING_to_UTF8` already
  takes a const ASN1 string.

- An AEAD result gates the send: SSU2 PeerTest/HolePunch/TokenRequest/Retry
  must not increment a length, transmit or charge bytes after encryption
  failure. Pass the real fixed-buffer capacity to the helper. Bound the SSU2
  frame before sizing any stack buffer from it.
- NTCP2, SSU2 and the ratchet require X25519. Probe generation, private
  key reload, public key export and agreement in both directions before
  accepting the provider. Shared decryptors must isolate the per-call
  EVP context. Never shallow-copy a provider owner. Check movement
  through the tunnel hop vector and verify shared callers under TSan.
  Ed25519 and
  RedDSA encoders are part of the success flag and zero the complete output
  on failure.
- The NTCP2 AEAD nonce is little-endian with a zeroed 4-byte prefix; the
  spec and `htole64buf` agree. Do not "correct" it to big-endian prose.

- Secret-blinded b33 resolution separates the blinding secret from the
  separate 32-byte client-auth key: SAM rebinds a supplied secret only when
  registered and fails closed when required material is absent; I2CP stores
  BlindingInfo in the router-wide registry and HostReply distinguishes
  secret/key/both. CLI secret files use the bounded base64 parser, wipe
  decoded bytes and never log either representation.
- NTP four-timestamp offset computation returns optional/fail-closed on
  invalid or out-of-range server values, and receive/transmit ordering uses
  wrap-aware seconds across the 2032/2036 rollover. RSA SigType 4/5/6 uses
  Java n||d private layout, PKCS#1 v1.5 for byte arrays and NONEwithRSA for
  prehashed callers; strict mode rejects the other encoding.

- I2CP type-4 HostLookup returns valid long-signing-key identities (including
  RSA/P-521) directly without requiring `GetSigningPublicKeyBuffer()`; exact
  HostLookup/DestLookup lengths reject trailing bytes. `CreateLeaseSet2`
  preflights and atomically installs every staged encryption key (including
  nonzero legacy key and provider support) before publishing a LeaseSet2;
  failure must leave the prior key map/publication untouched. OpenSSL 4.1 was
  exercised by the moving 4.x lanes while 4.0.x remains a documented coverage
  gap; CRY-237 is Implemented / static for `SecureBytes`-owned containers,
  while residual `std::string`/`std::vector` secret copies remain open.

- RSA verification default is strict: `IdentityEx`/`PrivateKeys` use Java
  byte-array `SHA*withRSA` DigestInfo; pass `RawDigest` explicitly only for
  SU3/hash-operand paths and raw RouterInfo fixture controls. `RSAVerifier`'s
  `LegacyAny` constructor default is compatibility-only. `Signer::Sign`
  returns `bool`, `Signer::SignVerified` verifies before publishing, and
  LocalLeaseSet2/LocalEncryptedLeaseSet2 self-verify (CRY-236 Implemented /
  static, not an open void-interface gap).
- Reseed trust directories follow Java: `.crt` anchors in
  `certificates/reseed`, `.crl` revocations in `certificates/revocations`;
  legacy `.crl` under `reseed` remains accepted, while `.crt` under
  `revocations` is ignored. Both complete manifests are SHA-256 digested and
  compared before publishing parsed state; trust files remain operator-
  provisioned and CRL signatures are deliberately not independently verified.
- Blinding raw-SPK construction validates 32-byte Ed25519/RedDSA points
  before retaining secret bytes; the bounded `BlindCache` keeps
  secret/auth material in `SecureBytes`, derives crypto outside its lock,
  uses seconds while I2CP announces milliseconds (ceiling conversion),
  and fails closed on reverse/destination collisions. The explicit
  `secretRequired`/FLAG_SECRET marker (including empty required secrets)
  is preserved through I2CP conversion and registry change detection and
  fails closed in `BuildBlindingKeyFromCache`/`DecryptLeaseSet2FromCache`;
  wire blind types are preserved/validated as RedDSA rather than coerced.
  `BlindCache` has a pure bounded Java-format line codec
  (`SerializePersisted`/`LoadPersisted`, 64 entries, 64 KiB file, 2048-byte
  line, strict canonical base64/identity/timestamp checks). Capture
  snapshots entry copies and `StateRevision` under one lock and serialize
  outside it; serialization fails closed and clears output for an empty
  required-secret marker instead of emitting an unsecreted line. NetDb
  persists through private artifact kind 17/class 24 only after Start,
  suppresses writes on damaged reads, retries failed writes, and never
  writes on Stop/destructor. Millisecond precision floors/ceils to native
  seconds. Encrypted LeaseSet2 cache decryption must pass the cached auth
  type as `expectedAuth`, match the inner identity signing key to the
  cached unblinded key, and never derive an unsecreted key for an empty
  marker.

## Do not

- Do not compile, configure, build, run CTest, sanitizers, fuzzers, Java
  peers, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare compile-free checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not disable signature/AEAD verification, lower key sizes, reuse nonces,
  accept unknown critical fields or add a cleartext fallback.
- Do not add a new cryptographic dependency or runtime download without an
  approved task, license review and CI build lane.
- Do not copy Java/GPL implementation text; implement from the specification.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Add known-answer tests and malformed-key/signature cases under `tests/`;
  register with `security` (and `i2p` where applicable).
- Use existing fuzzers where possible (`fuzz-signature-der`,
  `fuzz-protocol-bounds`, `fuzz-base-blinding`, `fuzz-ntcp2-blocks`,
  `fuzz-i2np-policy`, `fuzz-torrents-parsers`); add a target only for a new
  parser surface, with a checked-in corpus seed and per-target `-max_len`.
- Identify OpenSSL, LibreSSL/no-PQ, PQ-enabled, ASan+UBSan, UBSan-only and
  TSan lanes.
- Record any provider-specific behavior as pending, not passed, until the
  corresponding manual job runs.

- NTCP2's SipHash tag is 8 bytes while the peer-ordering digest is 16;
  both must use `OSSL_MAC_PARAM_SIZE` through `EVP_PKEY_CTX_set_params`, not
  the generic `EVP_PKEY_CTX_ctrl` digest-size control, or provider-backed
  OpenSSL can reject the session.
- Translation units that test `#if OPENSSL_PQ` must include `Crypto.h` (or
  `PostQuantum.h`) directly; relying on `Identity.h`/`Signature.h` to define
  the macro silently selects the non-PQ branch if the include chain changes.

## Tracking

Use `CRY`/C or the owning transport/client area. Record the primitive, trust
decision, test vectors, provider matrix and residual risk. Keep `PARITY-*` and
`NET-*` rows consistent. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Cryptographic boundaries](references/crypto-boundaries.md)
- [Threat model](../../../docs/security/threat-model.md)
- [Interoperability audit](../../../.agents/audits/interoperability/INTEROPERABILITY.md)
- [Global policy](../../../AGENTS.md)

When a provider derivation can fail, propagate its result through every
caller that would publish derived state. Derive into a cleansed temporary
buffer before replacing active Noise key material or resetting its nonce.
Run reference vectors alongside invalid-input or provider-failure controls.

Treat the boolean result as authorization to consume a derived buffer.
Reset a reusable provider HKDF context between requests and use a fresh
legacy context so mode and info cannot carry over. Reject geometry before
any output write or cleanup that relies on the rejected length.

For administrative encrypted LeaseSet authorization, test both local
identity and blinded remote label, the current daily store hash and
the inner authorization mode. Keep session keys authoritative. Check
revocation against reimport under a fresh ticket, and keep secret input
out of the administrative text protocol and presentation snapshots.

Raw signer adapters now return a boolean. Exercise both a false
provider outcome after a partial write and a true outcome with
unverifiable bytes. Neither may copy scratch to the caller. Keep the
Ed25519 function boundaries synchronized with both source contracts.

Trust diagnostics recompute validity on a detached inventory using
the copied public ASN.1 windows. Verify both forward expiration and
backward clock adjustment without reloading keys. The sorted display
cannot authorize a signer or replace live verification.

Trace the return type of both signing branches. PrivateKeys::SignVerified
returns SigningResult with an explicit boolean conversion. In a boolean
adapter use has_value() and retain verification. A successful contextual
conversion in a condition does not imply a valid return conversion.

Reseed trust certificates must pass `X509TimeWindow` at snapshot load
and again at SU3 verification; window-invalid anchors can remain in
`TrustInventory` diagnostics but must never enter `m_SigningKeys`.
Operator files are retained, and expired CRLs fail the whole snapshot
closed. CRL signature verification is deliberately not implemented and
must stay documented; do not turn observation into authorization.

Client-auth encrypted LeaseSet HKDF failures return the `AUTH_DATA_FAILED`
sentinel, never `0` ("no auth"), and temporary key material is cleansed
on every failure path. Keep the test-only single-shot failure seam
consumed atomically and never enable it in production.

Ed25519 capability probing is a real raw keygen/import/sign/verify round
trip that rejects a tampered signature; a name/context lookup alone is
not availability. ECIES ratchet sessions are keyed by
`RatchetSessionKey{CryptoKeyType, 32-byte public key}`, not by key bytes
alone; validate the session's recorded type/key before registration or
reuse, and remove by exact session object for delayed termination so a
successor is never disturbed. `GetRemoteStaticKey()` and
`GetRemoteStaticKeyType()` are individually locked legacy accessors, not
an atomic pair under concurrent replacement: consumers comparing a type
and key together (LeaseSet validation in Streaming/Destination) must use
one `GetRemoteStaticKeyIdentity()` snapshot, and tests must not infer a
pair across two separate `MatchesRemoteStaticKey()` calls.
