<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: index.

Documents project documentation.

-->

# Choosing an API

OpenI2Pd provides the same I2P client-facing protocols as the C++ router while
keeping all administration local and bounded. SAM negotiates versions 3.0
through 3.3; BOB is a legacy bridge; I2CP and I2PControl are disabled by
default. The [protocol reference](../../protocols/README.md) summarizes
versions and native limits, and the
[Java compatibility summary](../../compatibility/java-i2p.md) lists evidence
boundaries.

| API | Use it for | Reference |
|---|---|---|
| SAM | Language-neutral stream and datagram clients | [SAM](SAM.md) |
| BOB | Legacy bridge API; prefer SAM for new clients | [BOB](BOB.md) |
| I2CP | Java I2P-compatible destination/session control | [I2CP](I2CP.md) |
| I2PControl | Local JSON-RPC administration client | [I2PControl](I2PControl.md) |
| libi2pd | In-process C++23 libraries | [libi2pd](libi2pd.md) |

SAM, BOB, I2CP and I2PControl are optional services. Enable only the services
you need and keep their listeners on loopback unless a separate, reviewed
network boundary exists. HTTP and SOCKS can use configured outproxies.
The torrent engine restricts peer and tracker traffic to I2P.
Administration uses native interfaces.
