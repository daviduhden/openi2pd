<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable transports.
-->

# Transports

## NTCP2

- TCP transport with obfuscated handshake, Noise XK/XX variants and
  optional hybrid post-quantum negotiation.
- Leading-zero obfuscated length, handshake deadline, padding table and
  rejection of foreign netID must match Java.
- Published RouterInfo options must only advertise capabilities that
  are actually available from the active crypto provider.

## SSU2

- UDP transport with SessionRequest/Created/Confirmed, retry tokens,
  fragments, ACKs, RelayIntro/RelayResponse, PeerTest and HolePunch.
- Wire version and `pq` option use comma-separated capability values;
  RouterInfo options are one length-prefixed value.
- IPv4 and IPv6 addresses are independent; loopback, private, multicast
  and reserved peer-test targets remain refused.
- Shared socket ownership and PeerTest coverage retain open residual
  tracking in `NET-172`/`SEC-025`.

## Local transports

SAM/I2CP local listeners, the native TUI socket and IPC worker channels
use bounded local transports with authentication, deadlines and
closed typed grammars. They are not substitutes for I2P transport
interoperability. See [IPC protocol](../security/ipc-protocol.md).
