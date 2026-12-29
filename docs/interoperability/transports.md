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

## Connecting through a transport proxy

The [SOCKS5 association](https://www.rfc-editor.org/rfc/rfc1928.html#section-6)
is a local routing choice. It does not change SSU2 framing on the I2P
network. The TCP control peer, its numeric UDP relay and the I2P peer
can have different address families. An unspecified bound address uses
the control peer's address. A domain reply, zero port, fragment, nonzero
reserved field or unexpected UDP source is refused. Association identity
expires on TCP close, including queued packets when a later connection
selects the same relay. A failed setup or disconnect uses delayed retry.

The proxy applies to the selected transport. Confirm that no direct
listener, address or fallback survives a restart, address change or
failed handshake. Exercise both directions with a controlled relay.
Loopback fixtures alone cannot verify reachability from a Java router.

## Local channels

[SAM and I2CP](clients.md) connect applications to a router. The
[worker protocol](../security/ipc-protocol.md) coordinates local
processes. Test these separately from router-to-router traffic.
