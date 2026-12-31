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

The [NTCP2](https://i2p.net/en/docs/specs/ntcp2/) Options block has
a 12-byte payload. The current offer negotiates padding in sixteenths.
It offers neither dummy traffic nor added delay. Short options leave
the current agreement unchanged. A new complete offer replaces the
previous agreement within the local limits.

Each incoming handshake reserves one source slot until admission or
retirement. The limits are 512 slots, one per IPv4 address or ordinary
IPv6 /64. At this admission table, IPv4-mapped source addresses share the
IPv4 key. Yggdrasil peers use their full mesh address. These keys affect
local admission only; RouterInfo address selection separately skips
embedded IPv4-mapped literals as described below.

## SSU2

- UDP transport with SessionRequest/Created/Confirmed, retry tokens,
  fragments, ACKs, RelayIntro/RelayResponse, PeerTest and HolePunch.
- Wire version and `pq` option use comma-separated capability values.
  Each RouterInfo option is one length-prefixed value.
- IPv4 and IPv6 addresses are independent. Loopback, private, multicast
  and reserved peer-test targets remain refused.
- RouterInfo parsing and selection examine every valid address candidate
  rather than stopping at the first entry and skip IPv6 literals that
  embed an IPv4 address (for example `::ffff:192.0.2.1`) for both families.
  SSU2 has no Yggdrasil mesh transport: a Yggdrasil SSU2 RouterInfo entry
  is retained only for diagnostic listing and never contributes
  `SSU2V6` or becomes selectable.
- Check shared socket lifetime during simultaneous session teardown
  and peer tests. Session establishment alone gives no evidence about
  relay or hole punching.

### Confirming a session

The initiator checks the complete authenticated Data payload before
accepting the peer's response to SessionConfirmed. An explicit ACK
must cover packet zero, including when a later range reaches it below
a gap. No ACK may name a packet that has yet to be sent. A valid Data
packet without an ACK can also confirm receipt if the first ACK was
lost. A Termination block takes precedence.

A quiet responder may [repeat the acknowledgment](https://i2p.net/en/docs/specs/ssu2/#handshake-retransmission).
The native responder keeps one bounded copy of the validated initial
fragment. Only an exact repeat from the original endpoint can elicit
a new ACK. The implementation permits at most three repeats within 25
seconds. It uses fresh packet numbers and preserves the relay tag.
Receiving authenticated Data or closing the session retires the copy.
The cap and delay are local policy.

For interoperability testing, drop the first ACK in each direction
with both a quiet and an active responder. Verify fragment loss and
reordering, an ACK ending just above zero, endpoint migration, expired
relay responses and simultaneous PeerTest sessions. Keep direct tests
separate from proxy and introducer tests.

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
