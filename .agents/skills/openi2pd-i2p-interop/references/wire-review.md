<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd I2P wire review reference.
-->
# I2P wire and behavior review

Use with `SKILL.md`. This map is a starting point for static comparison; it is
not a claim of compatibility.

## Reference pin

Functional equivalence and bidirectional interoperability with the latest
stable I2P Java release are priority objectives. Compare both caller directions
and producer/consumer formats; never declare compatibility from source
inspection or parser vectors alone, and never weaken security for parity.

- Product: latest stable I2P Java
- Current target: `i2p-2.14.1` (re-check the latest stable tag read-only and
  update provenance before changing the target)
- For PROP-302 run the Java peer only in the manual Linux lane.
  Keep the class output outside the checkout. Require both split
  directions for each pattern and initiator. Transport framing,
  retransmits and ratchet delivery require separate evidence.
- For destination fixtures distinguish Java stream serialization from
  the fixed-slot array overload. Compare consumed bytes, signed padding
  and the following field independently in `test-protocol-bounds`.
- Target commit (peeled tag): `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`
- Tag object: `1e85daffd1d5ab4add91a0fc7af30525dcca2808`
- Verification: official remote tag refs inspected with `git ls-remote`.
- Historical audit baseline: `i2p-2.13.0`, commit
  `9134f808337b401e8e53c73734c81fab04280c9d`. Existing matrices and findings
  have not been re-audited against 2.14.1; retain version-specific fixture and
  validation provenance.
- Location: external read-only checkout selected by the coordinator; never
  vendored into this repository or downloaded by a build.
- Source of truth for open work: `.agents/audits/interoperability/INTEROPERABILITY.md` and
  `.agents/audits/feature-parity/FEATURE-PARITY.md`.

## Surface map

| Surface | C++ | Java reference area | Fixtures / tests |
|---|---|---|---|
| NTCP2 handshake/data | `libi2pd/NTCP2.*` | `router/transport/ntcp2` | `test-ntcp2-*`; `tests/interop/vectors` |
| SSU2 handshake/data | `libi2pd/SSU2*`, `SSU2Session.h` | `router/transport/ssu2` | `test-ssu2-*` |
| I2NP | `I2NPProtocol.*`; `test-i2np-database-bounds`, `fuzz-i2np-database` | `router/I2NP*` | `test-protocol-bounds`, interop I2NP vectors |
| RouterInfo/LeaseSet | `RouterInfo.*`, `LeaseSet.*` | `data/RouterInfo`, `data/LeaseSet*` | `test-routerinfo-*`, `test-leaseset*` |
| netDb | `NetDb.*`, `NetDbRequests.*`, `KadDHT.*` | `router/database`, `router/netdb` | `test-netdb-*`, `test-kad-dht` |
| SAM | `libi2pd_client/SAM.*` | `client/sam` | `test-sam-*`, SAM vectors |
| I2CP | `libi2pd_client/I2CP.*` | `client/I2CP*` | I2CP vectors, `test-addressbook` |
| Streaming | `libi2pd/Streaming.*` | `client/streaming` | `test-streaming-*` |
| Datagram | `libi2pd/Datagram.*` | `client/datagram` | `test-datagram-*` |
| Tunnels/Garlic | `Tunnel*`, `Garlic.*`, `TransitTunnel.*` | `router/tunnel`, `router/garlic` | tunnel/garlic tests |
| I2PTunnel/proxies | `libi2pd_client/I2PTunnel.*`, `HTTPProxy.*`, `SOCKS.*` | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/*` | `test-i2ptunnel-*`, `test-proxy-auth`, `test-socks-*`, prepared `tunnel-proxy-exchange.sh` |
| Crypto/ratchet | `ECIESX25519AEADRatchetSession.*`, `Signature.*` | `crypto`, `router/crypto` | crypto/ratchet tests |

## Differential checklist

1. Capture the exact tag/commit and Java method used for comparison.
2. Record the C++ function and line, not only a file name.
3. Compare framing: magic/version/type, length units, endianness, checksums.
4. Compare required and optional fields, defaults and unknown-field behavior.
5. Compare limits: maximum message, field, count, nesting, time window.
6. Compare validation order and side effects before/after validation.
7. Compare signature/identity binding and key-selection rules.
8. Compare retry/replay/expiry/correlation behavior.
9. Compare error categories and whether the peer should close, reject or ignore.
10. Record a verdict: equal, deliberate divergence, unsupported, or pending.

## Fixture rules

- Valid and malformed cases are deterministic and checked in.
- Each case has a `.hex` payload and `.case.json` metadata.
- Provenance states whether a case is hand-built, derived from a specification
  or generated from a reference run.
- Never place a private key, live peer address or public-network capture in a
  fixture.
- A fixture that exercises a parser must assert the exact rejection/acceptance
  boundary, not only a generic failure.

## Dynamic gate

A controlled run needs a Java router on an isolated host/namespace, explicit
peer exchange and no public-network dependency. It should cover both transport
directions, tunnel builds, LeaseSet2/EncryptedLeaseSet, SSU2 peer test/relay,
IPv6/MTU and LibreSSL/no-PQ/PQ combinations where applicable. For I2PTunnel
and proxies run `tests/interop/tunnel-proxy-exchange.sh` only in the opt-in
manual Linux job, with loopback/private-netid isolation and negative
loopback/clearnet checks; the script is never a local validation step. This
run is manual CI evidence, not something a reconnaissance subagent may
execute.
