<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Feature inventory for the current review

These entries extend the [project feature table](FEATURE-PARITY.md).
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
| FEAT-0435 | Local native embedding | Checked lifecycle and explicit configuration through C++, C and Go | STATICALLY_REVIEWED | NOT_APPLICABLE | TESTS_WRITTEN |
| FEAT-0436 | Local storage policy | Share directory ownership from first cleanup through final persistence | STATICALLY_REVIEWED | NOT_APPLICABLE | TESTS_WRITTEN |
| FEAT-0437 | RFC 1928, local transport choice | Suppress direct publication, admit IPv4 and IPv6 relays and retire stale associations | STATICALLY_REVIEWED | INTEROP-0437 PARTIAL | TESTS_WRITTEN |
| FEAT-0438 | ExploreJob, MessageWrapper | Select floodfill envelopes and retain the original referral path restrictions | STATICALLY_REVIEWED | INTEROP-0438 PARTIAL | TESTS_WRITTEN |

SAM and netDb decisions belong to the router. The scheduler needs no
additional user controls. Only topic import changes the control input.

All states above remain static or test-prepared; no current-source run exists.
The complete pending VALIDATION-0424 through VALIDATION-0452 and
VALIDATION-4501/4504 through VALIDATION-4535 register, mixed-role scenarios
and migration rows are in [validation.md](validation.md). Current register
totals are 153 feature rows, 385 proposal rows / 264 unique IDs / 19 batches
and 88 test rows (see [coverage](../parity/coverage.md)); existing CI run
`52887020976` on `ccf8b97d2` is failure evidence only. Known parity gaps
tracked there include Android mail's transient tunnel keys and session-only
drafts/cache, Android IRC's lack of OTR, multi-network or background session
(and blocked NickServ/ChanServ commands), and the absence of automatic
native/Java migration for keys, configuration, metainfo and resume state.
Checked-in parser fixtures remain the historical 2.13.0 corpus, not
`i2p-2.14.1` target validation.
