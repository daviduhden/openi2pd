<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# IRC and private message compatibility

The source comparison targets [I2P Java 2.14.1](java-i2p.md)
and its [IRC tunnel filters](https://github.com/i2p/i2p.i2p/tree/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/apps/i2ptunnel/java/src/net/i2p/i2ptunnel/irc).
A tunnel passes selected IRC commands between a client and a server.
The standalone [native client](../user-guide/irc/README.md) (Unix and a
statically reviewed [Windows client](../user-guide/irc/windows.md)) has
its own narrower command set. Entries below describe the source. Live
exchanges with independent clients and servers remain unverified; Windows
runtime validation is pending.

| Feature | Native implementation | Limits to check |
|---|---|---|
| Registration and commands | `CAP LS 302`, `NICK` and `USER`, channels, queries, topic, names, modes and selected numeric replies | No arbitrary raw commands, DCC helper, channel passwords or automatic device identification. |
| Reply order and [ISUPPORT](https://modern.ircdocs.horse/#rplisupport-005) | Match numerics to the current nickname and replies to complete outbound requests. Apply replacements and removals of recognized features. | Split the request and its response across writes. Change case mapping or [multi-prefix](https://ircv3.net/specs/extensions/multi-prefix.html) during a roster update. If the server never ends the old list with `366`, reconnect before requesting another list. |
| [Capability negotiation](https://ircv3.net/specs/extensions/capability-negotiation.html) | Request the intersection of announced and supported features, including `cap-notify` for agreed changes after registration | Only use acknowledged capabilities. Check split replies, refusal and changes after registration. |
| [IRCv3 extensions](https://ircv3.net/irc/) | `multi-prefix`, `server-time`, `account-notify`, `account-tag`, `away-notify`, `extended-join`, `cap-notify`, `message-tags`, `invite-notify`, `chghost`, `userhost-in-names` and `standard-replies` | Account information from IRC never verifies a person's OTR key. Message tags are parsed within the 256-byte tag budget; unknown tags are inert. Host-changing metadata is not retained. No history, batch, typing or reaction negotiation. |
| [Message format](https://modern.ircdocs.horse/) | Bounded incremental parsing of tags, prefix, command and up to 15 parameters | The native tunnel allows 510 bytes before the line ending, including tags. The local tag budget is 256 bytes. Extended lines and some vendor tag keys can fail. |
| Filtering | Preserve CTCP `ACTION`. Reject file exchange requests and conversational text beginning with `DCC ` or `XDCC ` as a conservative privacy policy. Rewrite departure text and registration: the `USER` server/unused field is normalized to `localhost`/`*` and the realname follows the last colon like Java `IRCFilter`. | Use the actual tunnel for compatibility testing. Passing the parser alone says nothing about the filter. |
| Authentication | A filtered tunnel can pass `PASS` and `AUTHENTICATE` for other clients | The native interface has no password, SASL or certificate editor. Never send credentials in a message. |
| [OTRv3](../architecture/otr.md) | Optional system libotr 4.x provider for one-to-one `PRIVMSG` with explicit public fingerprint decisions and shared-secret SMP (`/otr smp`, `/otr smp-abort`); Windows requires a dynamic same-toolchain libotr/libgcrypt provider | Both peers must accept the query and fragmentation rules. Peer SMP question text is not displayed and question mode is not initiated. No group encryption, OTRv4 or post-quantum claim. |
| Storage | Bounded memory history, optional separate identity directories | No message database, permanent archive or automatic profile migration. |

## Interoperability scenarios

Use private, synthetic accounts and a controlled IRC service reachable
only over an isolated I2P network. Record the client, router, provider,
server version, enabled capabilities and observable outcomes for each
direction. Never include private keys, live addresses or transcripts in
reports.

| Endpoints | Required observations |
|---|---|
| Native client via OpenI2Pd to a controlled IRC server | Connect, negotiate a subset, exchange UTF-8, join, change mode, rename, leave, reconnect and close. Replace the listener during connect and require refusal. |
| [Android IRC](../user-guide/irc/android.md) via the built-in router | Compare one foreground connection, registration, fragmented reads and command refusals with the terminal. Stop the view and retire the binding before reconnecting. No OTR, automatic reconnect or multi-network session. |
| Independent client via Java I2PTunnel to the same service | Establish a baseline for registration, prefixes, tags, control filtering and the wire size seen by the server. |
| Native client via an explicitly trusted Java tunnel | Repeat both roles using the exact local and remote port mapping. Confirm that native route attestation is unavailable. |
| Other client via OpenI2Pd | Compare ordinary IRC, CTCP ACTION, DCC rejection and both server registration methods. |
| Mixed routers and independent OTRv3 clients | Compare fingerprints out of band. Exchange long and short messages both ways, interrupt a fragmented reply, change identity and nickname, disconnect and require a fresh session. Verify no private plaintext on the wire under required or verified-only policies. |

The `test-irc-protocol`, `test-irc-session`, `test-irc-isolated`, `test-irc-workspace`,
`test-irc-tunnel` and optional `test-irc-otr` cases cover local contracts,
including the newer IRCv3 negotiations, queued-transition cancellation,
`cap-notify`/`message-tags` negotiation and SMP success, mismatch and abort.
A successful pair of sessions using the same library cannot demonstrate
interoperability with another client.
