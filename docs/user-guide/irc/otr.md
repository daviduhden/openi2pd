<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Private IRC conversations with OTR

OTR protects one-to-one private IRC messages; the server still sees
nicknames, destination, approximate length and timing. Channel traffic,
notices and actions are not OTR-protected. The optional provider uses the
system libotr 4.1.1+ v3 interface and libgcrypt, on Unix and on Windows when
a dynamic same-toolchain provider is installed. Missing providers fail
closed for protected sends; private messages never fall back to plaintext.

## Compare fingerprints before trusting a peer

1. Choose the intended network and service. For verified-only chat, type
   `/otr policy verified` and confirm the network-wide change with **F8**
   (or the profile's bound confirmation key). Both people should choose
   their policy first.
2. Open the query with `/query Bob`; Bob opens a query for your nickname.
   Use `/otr start` and wait for the encrypted conversation to open.
3. Use **F5** or `/otr fingerprint` to read both fingerprints. Compare all
   five groups over an independently authenticated channel. Never trust a
   nickname, server account tag or inline assertion.
4. Type `/otr verify` followed by one space and the complete uppercase
   fingerprint, then confirm after checking the network, peer and
   fingerprint. Each direction is verified independently.
5. A changed fingerprint blocks chat in both directions until independently
   compared again. After verifying the new fingerprint, `/otr untrust`
   withdraws that trust decision; `/otr stop` ends the session.
   `/otr status`, `/otr policy` and `/otr refresh` remain available for
   inspection and renegotiation.

## Profiles and provider contract

Keep each profile in an absolute account-specific directory outside router
storage. Loading an existing profile never creates keys; creating a new
identity requires a fresh directory and refuses an existing one. On Unix it
is owner `0700` with `0600` regular single-link files and
an advisory exclusive lock. On Windows the directory requires a protected
DACL owned by the current user and limited to that user and SYSTEM (an
existing protected directory may also include built-in Administrators),
persistent ACLs, pinned non-reparse ancestors and an exclusive
`.openi2pd.lock` handle; created files have protected owner/SYSTEM ACLs and
the same 16 KiB ceiling. `identity.key` is create-only and
`verified` is replaced atomically only after the previous file matches.
Both files are **unencrypted at rest**; protect backups and disks.

The provider accepts only the exact `?OTRv3?` query, v3 frames, bounded
fragments (64 parts, 30 s reassembly timeout), one remote instance per
conversation and explicit public fingerprint verification. SMP, file
transfer, extra symmetric keys, OTRv4 and SASL are unsupported. On Windows
the provider must match the client's UCRT runtime and is built only for a
dynamic executable; do not link libotr/libgcrypt statically or mix CRT
families. Inspect the selected package's maintenance patches and staged
runtime DLL/licence closure before distribution.

See the full [OTR architecture](../../architecture/otr.md),
[Windows IRC guide](windows.md) and [IRC compatibility](../../compatibility/irc.md).
