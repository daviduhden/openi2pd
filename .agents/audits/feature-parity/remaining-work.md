<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Evidence still needed

Current release state (2027-01-02): OpenI2Pd 4.3.1 is published from tag
`v4.3.1` on validated commit `ee73c813d375ebc586ac343dd6498cc00b90d658`;
the December 31 dirty-descendant snapshot below remains historical.

Current dirty-descendant static changes (REG-0489–REG-0513,
VALIDATION-4515–VALIDATION-4535) join this evidence backlog: Snark helper/
harness fixes, SEC-4503 TLS credential policy, SU3 DSA-SHA1, clove/I2NP/
RouterInfo/NetDb parity, AddressBook signed ordinary properties, Android
internal-first data-dir migration and inverse-audit port/reseed/lock
fixes, HTTP proxy parity, Linux supervisor namespace/cgroup env wiring,
TUI semantic commands/secret history, I2PControl JSON-RPC/Host/ID parity,
mail zero-byte/empty/full wipe/display, Streaming/Datagram UTF-16 options,
I2PTunnel Java config parity, Windows desktop session shutdown, static
package Recommends, RouterInfo diagnostic/NetDb final review, final
integration scan fixes for HTTP interop 503 expectations, I2PTunnel
compression fixtures and RouterInfo legacy NTCP2 IPv4 fallback, and final
docs/skills synchronization with intentional boundary records. Existing
CI run `52887020976` on `ccf8b97d2` is failure evidence only (Snark static
helper dereference and I2PControl test const `X509_NAME` compile, fixed
uncommitted); no green claim was made at that snapshot; the latest published
release was then v4.2.0 and no `v4.3.0` tag existed.

1. Distinguish SAM greeting parity from successful session creation and
   binary stream transfer in both directions. The probe stops at HELLO.
2. Record actual RouterInfo lookups with Java and native floodfills.
   Include withdrawal of one tunnel direction and an already connected
   first peer. The queue fixture alone cannot observe the wire path.
3. Check preview, cancellation and topic identity on both user interfaces.
   Exchange metadata and verify pieces with Java and native seeders in turn
   on an isolated I2P network. Keep private torrents out of discovery.
4. Compare the heap with the prior tree using the same peer maps, file
   priorities and constrained scratch space. Separate selection costs
   from transfer throughput.

These tasks supplement the [project roadmap](https://github.com/daviduhden/openi2pd/blob/main/ROADMAP.md) and
[pending cases](validation.md). Broader application and platform parity
remain open.
