<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: BOB.

Documents project documentation.

-->

# BOB interface

BOB (Basic Open Bridge) is a legacy application-to-router bridge. It is
disabled by default (`bob.enabled=false`) and should not be selected for new
integrations; prefer [SAM](SAM.md) unless an existing client requires BOB.

The upstream interface is documented in the
[BOB documentation](https://geti2p.net/en/docs/api/bob). The native bridge
keeps the command subset and i2pd extensions described in
[i2pd-specifics](../i2pd-specifics.md), including session management
(`zap`, `quit`), tunnel control (`start`, `stop`, `status`, `list`, `clear`),
nickname/key operations (`setnick`, `getnick`, `newkeys`, `getkeys`,
`setkeys`, `getdest`) and tunnel configuration (`outhost`, `outport`,
`inhost`, `inport`).

Hostname resolution for `inhost`/`outhost` is bounded (8 seconds) and fails
the request closed on resolver timeout or failure; `.i2p` and `.i2p.alt`
names are refused before DNS. Keep the listener local and do not expose
private destination keys in diagnostics.
