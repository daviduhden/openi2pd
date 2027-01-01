<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability test matrix.
-->

# Differential test matrix

| Participants | Scope | Evidence to look for |
|---|---|---|
| Native parser and checked-in fixtures | Serialized structures and invalid input | Per-vector results and the fixture source revision |
| Native peers | Internal behavior | Native test results, including error paths |
| Java and native identity tools | Signing and verification in each direction | Accepted original and rejected tampered data for each key type |
| Java and native routers | Isolated loopback exchange on network ID 42 | Received application data from each sender |
| Java and native SAM bridges | Eight independent HELLO cases per listener | Version selection and refusal tokens |
| SAM 3.2 clients | Four stream pairs | Peer and port headers, exact binary content and end of stream in each direction |
| Java and native tunnel endpoints | HTTP, SOCKS and TCP services | Six transfers, twelve expected refusals and final completion; 4.3.0 run `53074756065` on `089cd1795` passed the tightened Java `reply=2,4`/EOF and native refusal probes with OpenSSL 3 and 4 |
| Java tunnel sections and native services | Java 2.14.1 field/`option.*` alias import, `delayOpen`, `useSSL`, proxy auth, DCC refusal, residual unmapped options | Prepared static parser/instantiation checks only (`test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`); verify instantiated listeners/options and mixed migration on the exact revision |
| SusiMail and native mail | Isolated POP3/SMTP servers and synthetic mail.i2p accounts | Compare envelope recipients (including Bcc absence), decoded headers, UTF-8, MIME parts, attachments, uncertain DATA outcomes and server retention in both directions. No live account or service is used. |
| Java IRC filters/I2PTunnel and native tunnel | Registration, `USER` normalization, CTCP ACTION, DCC/XDCC refusal, IRCv3 tags and line limits | Record the exact wire rewrite and both registration forms; native blocks conversational text beginning with DCC/XDCC as a conservative policy. |
| Independent OTRv3 client and native IRC | Query, direct and fragmented messages, SMP secret success/failure/abort/timeout, identity change, nickname change, reconnect | Compare public fingerprints out of band; require no plaintext under required/verified policies and validate poll-generated frames. Never use same-library loopback as the only pairing. |
| Independent OpenPGP/PGP/MIME client and native mail | Detached signature, encryption, combined sign/encrypt, malformed envelopes and missing keys | Verify signed bytes and decrypted content against the pinned engine; outer security leaves remain non-exportable attachments and provider failure never falls back to plaintext. |

Rows without a recorded exact-revision manual run remain static scenario
specifications. The Java/native router and tightened HTTP/SOCKS/tunnel-proxy
rows were exercised on the 4.3.0 commit `089cd1795` in run `53074756065` with
OpenSSL 3 and 4; the mail/IRC/OTR/PGP/MIME rows have prepared native synthetic
fixtures only and claim no mixed live exchange.

The [mixed router harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/mixed-router-exchange.sh)
and [tunnel and proxy harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/tunnel-proxy-exchange.sh)
use synthetic peers. The Linux workflow exposes `java_mixed_interop`.
Keep results separate for each OpenSSL major. A destination readiness
message allows the peer to start. The proxy harness emits `TUNNEL_PROXY_OK`
after the transfer and refusal checks. The historical 4.2.0 run recorded
`PROXY_PROBE_OK socks-negative reply=2` for the Java SOCKS negative case; the
tightened probe requires the Java sequence `reply=2,4` plus exact EOF (and
the native single refusal). That tightened probe passed on the 4.3.0 commit
`089cd1795` in run `53074756065` with OpenSSL 3 and 4. The historical result
still cannot be reused as evidence for a different revision.

### Connection roles

| Connector | Acceptor | Source port | Destination port |
|---|---|---:|---:|
| Java | openi2pd | 31001 | 41001 |
| openi2pd | Java | 31002 | 41002 |
| Java | Java | 31003 | 41003 |
| openi2pd | openi2pd | 31004 | 41004 |

These are SAM stream ports. The I2CP payload exchange uses 1234 and
2345 in opposite directions. Each SAM direction carries 11 bytes
sent with the command and 66,048 more bytes. A stream passes only
with all 66,059 bytes and exact EOF. The fixture checks the signed
RouterInfo files again after both writers stop. Keep the four stream
reports separate from tunnel and proxy checks. In particular, the
Java 2.14.1 SOCKS5 refusal path sends reply 2 followed by reply 4
for the three synthetic negative targets. The native proxy sends
one refusal. Compare the full expected sequence for each implementation.

These cases leave separate pending observations for transports/NTCP2/SSU2
role swap, proxy and relay; floodfill role swap, LeaseSet lookup and tunnel
renewal/go-away; SAM FORWARD/ACCEPT/RAW and Datagram2/3; I2CP
HostLookup/BlindingInfo; Android device mixed-peer/SAF recovery; and
native/Java migration. They are explicit pending rows in the
[parity validation register](../compatibility/known-limitations.md#pending-mixed-role-and-migration-scenarios);
none has been executed on the 4.3.0 revision.
See the [fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
and [interpretation guide](validation.md).
