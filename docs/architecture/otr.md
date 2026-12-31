<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Private IRC conversations with OTRv3

The optional desktop IRC client uses the system
[Off-the-Record Messaging library](https://otr.cypherpunks.ca/) for
one-to-one conversations on Unix and Windows (dynamic same-toolchain
provider). See the [user guide](../user-guide/irc/otr.md). OTR protects the contents of a private message.
The server can still observe nicknames, the destination of a message,
its approximate length and timing. Channel traffic, notices and actions
have no OTR protection. The local terminal and the peer can see the text
of an accepted message.

## Compare fingerprints before trusting a peer

1. Select the intended account and I2P service. To require verification
   before sending or displaying private messages, type
   `/otr policy verified` and review the **network-wide** change with
   **F8**. Both people should choose their policy before starting.
2. Open the private conversation with `/query Bob`. Bob should also open
   a query for your nickname. Check the selected peer, then use
   `/otr start`. Wait for the encrypted conversation to open.
3. Use **F5** or `/otr fingerprint` to read the fingerprints. Compare
   **all five groups** of the peer fingerprint with the local fingerprint
   shown by the other person over an independently authenticated channel.
   Never use a nickname, server account tag or an assertion in the same
   conversation as proof.
4. Return to the conversation and type `/otr verify` followed by one
   space and the complete fingerprint in uppercase groups separated by
   single spaces. Omit the nickname. The terminal refuses pasted
   commands. Check the network, service, selected peer and fingerprint
   again before confirming with **F8**. **Esc** cancels the review.
   Each person verifies the other independently.
5. If the fingerprint changes, stop and check why. A changed key blocks
   chat in both directions. Compare the new fingerprint independently
   before replacing the old decision; `/otr untrust` removes an old
   verified decision only after the peer is verified again. To end the
   encrypted exchange, use `/otr stop`.

## Shared-secret authentication (SMP)

With an encrypted conversation open, both people can run `/otr smp` and
enter the same short-lived shared secret at the separate masked prompt.
The secret is never shown in the chat, event history or command
completion, and the client refuses a literal secret argument in the
normal editor. Use `/otr smp-abort` to stop an active exchange. A peer
may also request SMP first; F5 or `/otr status` shows the selected peer's
SMP state and progress. A peer's question text is not displayed or
copied: the client only records that a question was asked. Do not initiate
question mode; the client exposes shared-secret mode only.

Successful shared-secret comparison promotes the active fingerprint to
verified and persists that decision with the same atomic trust-file
replacement as `/otr verify`. A mismatch, abort or protocol error leaves
the existing fingerprint trust unchanged and never falls back to
plaintext. If the peer asks a question, answering it proves your identity
to the peer but does not authenticate the peer to you, so success in that
role does not verify the peer. SMP attempts expire after 120 seconds;
each conversation has at most one active attempt and the client rejects
a second start while one is active, while allowing a retry after failure
or completion. Secrets are limited to 256 UTF-8 bytes. The provider copies a
secret only for the library call, cleanses its own buffer and stores no
secret in events, files or snapshots. libotr hashes the secret with the
fingerprints and session ID; its temporary hash buffer remains under the
library's allocation and cleanup rules, which the adapter does not replace.
Terminal SMP events, local abort, timeout, reset, forget and disconnect call
`otrl_sm_state_free` so the secret-derived GCrypt MPIs do not survive an
attempt; a timeout also emits an `SMP_ABORT` TLV so an independent peer does
not wait indefinitely.

The required-encryption policy allows an encrypted conversation with an
unverified peer. It cannot establish who controls that key. The verified
policy suppresses unverified text and requires a fresh send after
verification. A failed encryption, incomplete negotiation or disconnect
never causes the provider to retry in plaintext. If the conversation
or security state changes while you edit, cancel the rejected draft,
check the new state and retype. A closed and reopened query can have
the same nickname. While a local nickname change awaits confirmation,
the session blocks private chat and trust actions. A confirmed change
retires the old exchanges. Resume OTR with the original profile
nickname. After a rejected exchange, explicitly open a new query or
use `/otr start` again to admit new protocol messages from that peer.

## Identity and private storage

The standalone process creates an identity only after an explicit local
request. Incoming messages cannot generate keys. Each profile belongs to
one configured nickname, exact I2P destination and remote service port.
Port zero is a distinct service. Changing just the local loopback port
preserves the identity. A name from the I2P address book can be remapped.
Check the route independently before use.

Use the offline creation form with one network, an absolute
`--otr-profile` directory and `--create-identity` followed by that
network's local label. Leave out connection, tunnel and channel options.
Read the complete account, service, profile path and storage warning on
the terminal before pressing **F8**. Any other key cancels creation.
For normal use, keep the same network and profile settings and omit
`--create-identity`.

Use an absolute, account-specific path in a private local filesystem
outside the router's data tree. Keep the parent directory in place.
Creation requires an unused leaf name. On Unix the provider walks
directory descriptors without following symbolic links and holds an
exclusive advisory lock on the user-owned `0700` leaf; it requires regular,
single-link, user-owned `0600` files of at most 16 KiB. On Windows it pins
non-reparse ancestors, requires a protected DACL owned by the current user
and limited to that user and SYSTEM (an existing protected directory may
also include built-in Administrators) with persistent NTFS ACLs, rejects hard
links/device names/UNC and device paths, holds an
exclusive delete-on-close `.openi2pd.lock` handle while the profile is open,
and creates files with protected owner/SYSTEM ACLs (the same 16 KiB limit).

| File | Contents and update rule |
|---|---|
| `identity.key` | One libotr private key. Creation cannot replace another key. Keep it secret. |
| `verified` | Format version, account, local public fingerprint, explicitly verified peer records and an end marker. The provider checks the previous contents before replacing the file. |

These files are **unencrypted at rest**. POSIX permissions and advisory
locking, or Windows ACLs and the delete-on-close lock handle, cannot protect
them against another process with the same user rights.
Protect backups and disk storage accordingly. A missing, unsafe or
inconsistent file stops loading. An interrupted update can leave a
`.pending` file or an incomplete directory. Preserve the directory for
private recovery. Do not send it with a bug report. A failed directory
sync can leave an uncertain trust decision. Reopen the profile and
compare fingerprints again before resuming.

The provider keeps session keys, fragments and instance tags in memory.
It remembers observed peer fingerprints while the profile is open and
persists only verified decisions. IRC scrollback can contain decrypted
messages. The provider writes no transcript and sends no private keys to
router IPC. Complete erasure of library buffers, terminal history, swap
or crash dumps is outside the adapter's control.

## Provider contract

Enable `I2PD_BUILD_IRC` and `I2PD_WITH_OTR` for the dynamically linked
Unix or Win32 desktop target. On Windows select a same-toolchain dynamic
libotr 4.x and libgcrypt provider using the same UCRT runtime as the
client. The current CMake discovery does not inspect provider import-table
linkage or CRT family, so the packager must verify both; static provider
linking and mixed CRT families are unsupported. The provider DLL/licence
closure must be staged by the packager. Use maintained,
patched system packages for libotr 4.1.1 or later in the 4.x series and
libgcrypt. The upstream 4.1.1 release dates from 2016. Review [distribution security maintenance](https://security-tracker.debian.org/tracker/source-package/libotr)
and the exact package revision before deployment. An upstream version
number alone cannot establish patch coverage. The libotr library is
licensed under LGPL 2.1. The client uses its public library interface
and includes no toolkit, test suite or bundled implementation.

Keep libotr in the standalone process. Its initialization installs
[process-wide libgcrypt allocation handlers](https://www.gnupg.org/documentation/manuals/gcrypt/Allocation-handler.html).
The adapter rejects a finalized libgcrypt environment and FIPS mode.
It makes no change to the router's OpenSSL or LibreSSL policy.
The provider must outlive its session. One thread owns library calls,
including the periodic `otrl_message_poll` that retires stale negotiation
state. Reset drops all conversations and buffered replies. A new
connection uses fresh instance tags.

The client uses a restricted profile of the
[OTRv3 specification](https://otr.cypherpunks.ca/Protocol-v3-4.1.1.html).

| Boundary | Behavior |
|---|---|
| Negotiation | Only the exact `?OTRv3?` query is accepted. No whitespace offer, explanatory text, v1 or v2. Both parties must support this profile. |
| Instances | One remote instance per active conversation. Tags last one IRC connection. Other clients can expect persistent installation tags. |
| Fragmentation | Up to 64 ordered fragments per body. Incoming direct frames are bounded by the 510-byte IRC line budget (practical payload is smaller after prefix/target), incoming fragments are bounded by that same line budget, and outgoing fragments use 256 bytes to reserve room for IRC prefixes and tags. LibOTR poll-generated frames are validated and queued through the same bounded path. Reject inconsistent counts, reordered fragments and conflicting inner and outer instance tags. An intervening unfragmented private message from that peer discards the partial body. |
| Timeouts | A partial fragment chain has 30 seconds. Negotiation has 60 seconds, including any final Signature reply held for a changed fingerprint. SMP has 120 seconds per attempt. Repeat the handshake or comparison if it takes longer. |
| Trust | Up to 64 remembered peers per open profile. Only the exact active public fingerprint can be verified. SMP uses libotr's `otrl_message_initiate_smp`, `otrl_message_respond_smp` and `otrl_message_abort_smp` shared-secret flow; question text is not displayed and question mode is not initiated by this client. File transfer, extra symmetric key and application-specific TLV requests remain unsupported. |

The synthetic `test-irc-otr` fixture exercises two providers through
in-memory IRC sessions, replacement keys, cancellation, SMP success,
mismatch, abort and profile refusals. It cannot establish interoperability with another implementation
or the behavior of a live tunnel. Check both roles against an independent
client in an isolated environment, including tag handling, long lines,
reconnects and a changed key. Check allocation and cleanup across repeated
handshakes on the selected distribution build.
