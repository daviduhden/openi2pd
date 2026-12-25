<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable client protocols.
-->

# Client protocols

## SAM

SAM v3 control grammar, session creation, stream connect/accept/forward,
datagram and raw subsessions are implemented natively with bounded
line/frame parsing. Duplicate parameters, invalid version grammar and
secret operands are rejected without logging secrets. Protocol-aware
listeners and `.b33.i2p` resolution follow Java 2.14.1 rules.

## I2CP

Session creation/destruction/reconfiguration, HostLookup, BlindingInfo,
LeaseSet creation, application messages, delivery status codes 0..23 and
`reliability=none` handling are implemented. Local LeaseSet authorization
receipts now use generation-fenced pending request state, bounded ordered
lease snapshots, a five-failure retry ladder, unchanged-lease suppression
and Java LS1/LS2 timestamp fudge (`PROP-2006` partial); legacy type-21
selection and NetDb receipt/client-sub-DB separation remain open.

## Streaming and Datagram

Streaming implements signed SYN/SYNACK, windows, retransmission,
CLOSE/RESET, bounded close state and per-destination access/limit
policies. Datagram1/2/3 and RAW enforce bounded framing, identity
selection and replay/authentication rules; SAM limits stay separate
from the 61 KiB wire ceiling.

## Proxies and I2PTunnel

HTTP, HTTPS CONNECT, SOCKS4/5, IRC server/client and Streamr tunnels use
native C++23 handlers. Clearnet/private targets are refused except for
explicit outproxy behavior; no desktop JVM or web admin console exists.
