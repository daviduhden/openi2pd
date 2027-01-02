<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperability validation status.
-->

# Reading interoperability results

## Historical evidence and current target

For the [4.3.0 release](../releases/4.3.0.md#release-evidence), the recorded
Linux mixed job (`53074756065` on `089cd1795`) exercised I2CP round trips,
Java/native router exchanges and the tightened HTTP/SOCKS/tunnel-proxy matrix
with Java 2.14.1 on OpenSSL 3 and 4, including the Java sequence `reply=2,4`
plus exact EOF and the single native refusal. The historical
[4.2.0 release](../releases/4.2.0.md#release-evidence) run at `083c2f235`
recorded only `PROXY_PROBE_OK socks-negative reply=2` and remains historical
evidence for that revision. A result from another release or commit cannot
establish compatibility for a different revision. The 4.3.1 release
repeated the isolated mixed exchange on OpenSSL 3 and 4 in Linux runs
`53280244530` and `53280275787` on commit `ee73c813d`, including the full
eight-role I2PSnark matrix; the earlier 4.3.0 evidence remains historical.

The current comparison target is `i2p-2.14.1` at
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (annotated tag
`1e85daffd1d5ab4add91a0fc7af30525dcca2808`). The checked-in JSON/hex parser
fixtures retain their `i2p-2.13.0` corpus provenance at
`9134f808337b401e8e53c73734c81fab04280c9d`. The static validator checks
their hashes and cited Java source against that historical corpus commit; it
does not re-derive them for 2.14.1. The 4.3.0 run recorded live Java router
and mixed tunnel/proxy exchanges on `089cd1795`, but no differential parser
run against re-derived 2.14.1 fixtures is recorded.

## Current target and fixture statuses

The table separates checked-in or prepared static coverage from pending
current-target or dynamic validation; rows not covered by the 4.3.0 live
exchanges remain prepared/static.

| Format or protocol area | Checked-in / static coverage | Pending current-target or dynamic validation |
|---|---|---|
| DLM/DatabaseLookup reply key `0x12` | Checked-in vector recorded as `known_gap`: Java accepts the wire form; native structurally parses the 32-byte public key as parse-only but fails closed with no encrypted response because the proposal-154 derived KDF is absent | Keep the fail-closed no-encrypted-response behavior; derive/validate the KDF against 2.14.1 before claiming parity |
| I2PTunnel configuration import | Prepared static parser/instantiation coverage (`test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`) normalizes Java 2.14.1 field/`option.*` aliases, rejects conflicting/malformed mapped values and unsupported `delayOpen=true`/`useSSL=true` types, maps DCC opt-in inert and leaves residual options unmapped | Run mixed native/Java configuration import and verify `delayOpen` private-exclusive lifecycle, `useSSL` listener/backend mapping, proxy auth, DCC refusal and unmapped option behavior on the exact revision |
| DSRM sender binding | `dbsr-*` layout vectors checked in (2.13.0 provenance); `dsrm-unqueried-sender` is Capture | Capture valid/invalid sender-binding fixtures and observe Java/native floodfill queues with and without tunnels |
| Tunnel-build time windows | Boundary rules live in `templates/tunnel-build-time-windows.json`; encrypted records are Capture | Capture encrypted ElGamal/ECIES/short records and run both directions at window boundaries |
| SAM 3.3 | `sam-hello-*` includes the 3.3-only HELLO case; session/subsession add/remove is Dynamic/Capture | Run SAM 3.3 HELLO, session, `ADD`/`REMOVE`, FORWARD/ACCEPT/RAW and subsession scenarios against both bridges |
| MetaLeaseSet (type 7) | Native parse/store/serve static code paths; Java-generated `meta-ls2-*` fixtures are Capture and cross-type earliest-date rule is unvalidated | Capture valid/malformed fixtures and compare store lookup/replacement with Java |
| I2CP HostLookup / BlindingInfo | `i2cp-hostlookup-hash` and `i2cp-blindinginfo-hash` checked in (2.13.0 provenance); option/auth variants are Capture/Dynamic | Exercise HostLookup types 2/3/4 and BlindingInfo type 42 (destination/key/host, DH/PSK/secret), timeout/rollover and grant scope in both directions |
| Datagram2 / Datagram3 | Native parsing/signing/options/first-contact static paths; no checked-in dynamic vectors; `d2-*`/`d3-*` are Capture/Dynamic | Capture minimum, options, offline signature, bad/truncated and first-contact cases; compare Java/native sender bounds and empty payloads |
| SAM 3.2 framing / stream roles | SAM stream exchange and proxy probe fixtures are prepared; tightened proxy probe passed in 4.3.0 run `53074756065`, while the historical 4.2.0 result used the older `socks-negative reply=2` detail | Four SAM stream role pairs remain pending |

Prepared native tests touch several of these areas statically (for example
`test-sam-subsessions`, `test-i2cp-blinding-info`, `test-datagram-version-dispatch`,
`test-leaseset-encrypted-freshness` and `test-netdb-dsrm-correlation`), but
they are test-prepared/static only, have not run for the current source and
do not replace Java 2.14.1 fixtures or mixed runs. Pending mixed-role rows
for these and related areas are tracked in the
[parity validation register](../compatibility/known-limitations.md#pending-mixed-role-and-migration-scenarios);
they have not been executed and require authorization for a manual run on
the exact revision.

## Reporting a result

A useful report identifies both revisions, the Java tag, platform, crypto
provider, topology, test case, direction, expected result and actual
result. Include the run and job links. Remove private keys, session tokens
and user destinations from excerpts.

A parser result establishes how one implementation treats a particular
byte sequence, and only for that source revision. An identity exchange
covers the selected keys and signature formats. A live exchange establishes
only the roles and payloads that completed. Report timeouts, missing cases
and skipped jobs separately. Bidirectional evidence requires successful
exchanges with the roles reversed on the same revisions.

See the [test matrix](test-matrix.md) and [CI coverage](../maintainers/continuous-integration.md).
