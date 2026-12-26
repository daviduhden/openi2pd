<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable transports.
-->

# Transports

## NTCP2

- TCP transport with obfuscated handshake, Noise XK and
  optional hybrid post-quantum negotiation.
- Leading-zero obfuscated length, handshake deadline, padding table and
  rejection of foreign netID must match Java.
- Published RouterInfo options must only advertise capabilities that
  are actually available from the active crypto provider.

## SSU2

- UDP transport with SessionRequest/Created/Confirmed, retry tokens,
  fragments, ACKs, RelayIntro/RelayResponse, PeerTest and HolePunch.
- Wire version and `pq` option use comma-separated capability values.
  Each RouterInfo option is one length-prefixed value.
- IPv4 and IPv6 addresses are independent. Loopback, private, multicast
  and reserved peer-test targets remain refused.
- Check shared socket lifetime during simultaneous session teardown
  and peer tests. Session establishment alone gives no evidence about
  relay or hole punching.

## Local channels

[SAM and I2CP](clients.md) connect applications to a router. The
[worker protocol](../security/ipc-protocol.md) coordinates local
processes. Test these separately from router-to-router traffic.
