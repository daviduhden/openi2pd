<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Feature inventory for the current review

These six entries extend the [project feature table](../FEATURE-PARITY.md).
The states apply only to the named operation. See the [Java revision](reference.md)
and [pending cases](validation.md).

| Feature | Java behavior or source | Native operation | Implementation | Interoperability | Validation |
|---|---|---|---|---|---|
| FEAT-0424 | SAMHandlerFactory selects a supported version | SAM 3 numeric HELLO bounds | STATICALLY_REVIEWED | INTEROP-0424 STATICALLY_ALIGNED | TESTS_WRITTEN |
| FEAT-0425 | ExploreJob and SearchJob discover routers | Keep the parent route policy for deferred referrals | STATICALLY_REVIEWED | INTEROP-0425 PARTIAL | TESTS_WRITTEN |
| FEAT-0426 | MagnetURI accepts legacy links | Import a strict subset through TUI, Android or native torrent control | STATICALLY_REVIEWED | INTEROP-0426 PARTIAL | TESTS_WRITTEN |
| FEAT-0427 | Peers exchange block requests | Rank new pieces locally within file priority | STATICALLY_REVIEWED | INTEROP-0427 NOT_APPLICABLE | TESTS_WRITTEN |
| FEAT-0428 | Local operator trust policy | Resolve both lists before transport startup | STATICALLY_REVIEWED | INTEROP-0428 NOT_APPLICABLE | TESTS_WRITTEN |
| FEAT-0429 | TunnelPeerSelector.selectExplicit | Require compatible first hops for destination pools | STATICALLY_REVIEWED | INTEROP-0429 PARTIAL | TESTS_WRITTEN |

SAM and netDb decisions belong to the router. The scheduler needs no
additional user controls. Only topic import changes the control input.
