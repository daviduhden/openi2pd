<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Native mail transactions

The optional desktop client owns the POP3, IMAP and SMTP conversations.
It builds as a ncursesw terminal on Unix and as a Win32 console/VT program
on Windows; see the [Windows mail guide](../user-guide/mail/windows.md).
The protocol code borrows a channel for a single operation. It cannot
resolve a hostname, open a socket, read a file, or request a different
route. The [tunnel configuration](../user-guide/tunnels.md#optional-local-mail-client)
and the local router determine where the connection goes.

## Trust and lifetime

`mail/Tunnel.h` uses `applications/LocalSocket` for a nonblocking IPv4
loopback socket on the selected local port. It checks the configured mail
route before and after connecting through `applications/RouteGuard`; on
Windows that uses the protected named pipe and bounded concurrent listener.
A listening port alone cannot authenticate a destination. Review the
destination and remote service port before entering a password. A local
address book entry can change its mapping.

The tunnel shares one 45-second deadline across connection, reads and
writes. A cancellation or failed exchange retires the channel. The
protocol layer has no automatic reconnect or alternate service.
POP3 `USER` and `PASS`, IMAP `AUTHENTICATE PLAIN` and SMTP `AUTH LOGIN` or
`AUTH PLAIN` disclose the credentials to their respective providers. Base64
is reversible. These operations provide no additional TLS or end-to-end
protection.

The caller owns password input. A synchronous login borrows it for
that operation. Fixed buffers for terminal password input, IMAP PLAIN
operands and SMTP login responses are cleansed at scope exit. Each
transaction has its own prompt and worker. Protocol failures expose a
closed set of reasons and carry no account, password or server text.
Message contents, account labels, blind recipients and mailbox summaries
remain sensitive while their owners hold them in memory. Moving or
destroying a native message wipes owned headers, labels, body, attachment
bytes and the protected MIME wire image; this is memory hygiene, not
secure erasure of copies written elsewhere.

## POP3 reading and refreshing

`mail/Mail.h` uses one POP3 session implementation for numeric reads,
mailbox scans and reopening a selection. Numeric zero selects the last
message in the current session. An empty maildrop must report zero bytes.
A single `LIST n` result cannot exceed the `STAT` total and must equal it
when the maildrop holds one message. Each read checks the requested
ordinal, the echoed `LIST` number and the exact message length after reversing
dot stuffing. [RFC 1939 section 11](https://www.rfc-editor.org/rfc/rfc1939.html#section-11)
counts CRLF and excludes the extra quoting dot. A short response or
excess octet aborts retrieval. The client never issues `DELE`.

A scan checks the `STAT` count and total against the numbered `LIST`
rows. A successful `CAPA` limits the optional commands to the advertised
set. A server that explicitly rejects `CAPA` may still support `UIDL`
or `TOP`. In that case the session probes each command on first use
after login, as described in [RFC 2449 section 5](https://www.rfc-editor.org/rfc/rfc2449.html#section-5).
Each session records its own results. Rejection of an initial legacy
`UIDL` probe leaves a numbered list. Rejection of an advertised `UIDL`
aborts the scan.

When `TOP` is absent or explicitly refused, a header request can
download the full message under the same size checks as a read.
An invalid [status line](https://www.rfc-editor.org/rfc/rfc2449.html#section-4)
ends the scan before any fallback. A successful
[`TOP n 0`](https://www.rfc-editor.org/rfc/rfc1939.html#section-7)
must include the blank line separating headers from the body and
stop there. Malformed MIME in a complete response leaves that row
without headers. An oversized message keeps its number and size in
the list. A metadata-only scan never requests either `TOP` or `RETR`.

The owner may pass an earlier snapshot on the **same route**. A refresh
reuses headers only for the same account, opaque UIDL and size. It can
limit new header requests to the last few rows. A refresh may move a
known UIDL to a different ordinal. Opening an existing selection uses
stricter rules. A fresh session must confirm the same account, ordinal,
UIDL and size. A legacy server must answer `UIDL n` with that exact
number and ID. Refusal or mismatch ends the operation before `LIST n`
and `RETR n`. A change requires refreshing and selecting again. Typing
a number with **r** follows the same selection checks for a loaded
UIDL or IMAP list. Without UIDL, only an explicit numeric read can
select a POP3 message across sessions.
Discard snapshots on any change of service or account.

The terminal inbox retains headers for up to twelve rows. An explicit
header request captures the selected ordinal and up to eleven preceding
ordinals in mailbox order. The worker checks the account and listener
generation before login, then compares every requested row with a new
`STAT`, `LIST` and `UIDL` inventory before sending any `TOP` or `RETR`.
All numbers, IDs and sizes must match. A stale selection invalidates
the inbox. Cancellation or an unsuccessful `QUIT` discards the candidate
page. Only a complete refresh replaces the displayed snapshot.

## Read-only IMAP

The terminal client selects one incoming protocol at startup.
Both Unix and Windows accept `--imap`, which supplies the exact I2P
comparison key for a native mail route from loopback port 7661 to remote
port 143. `--imap-folder NAME` optionally selects one read-only mailbox
other than INBOX for that IMAP mode; absence means INBOX. The option
requires `--imap`, is accepted at most once, does not change the
APP-ROUTE destination key and cannot be combined with external tunnel
trust. The selected mailbox is fixed for the process; changing it requires
restarting the client. Every IMAP operation
requires a nonempty listener generation. Neither external tunnel trust
nor a failed IMAP operation authorizes another incoming route. SMTP
retains its fixed Postman destination and a fresh password prompt.

`--imap-folder` takes a printable, display-safe UTF-8 mailbox name of at
most 256 bytes. Empty values, invalid UTF-8, controls, bidirectional
format overrides, leading or trailing spaces, and the list wildcards `*`
and `%` are rejected before startup. Quotes, backslashes, ampersands,
spaces and non-ASCII names are supported. The value is a display name,
not a raw command fragment: IMAP4rev1 and dual-version sessions encode it
with modified UTF-7 ([RFC 3501 section 5.1.3](https://www.rfc-editor.org/rfc/rfc3501.html#section-5.1.3),
including `&-` for an ampersand), while IMAP4rev2-only sessions use
Net-Unicode UTF-8 ([RFC 9051 section 5.1](https://www.rfc-editor.org/rfc/rfc9051.html#section-5.1)).
The client then sends the validated mailbox as a quoted string with only
`"` and `\` escaped; it never emits a mailbox literal. INBOX is the
case-insensitive default alias and keeps the bare `EXAMINE INBOX` form.
All other mailbox names are case-sensitive UTF-8 display names with a
1,024-byte bounded wire/quoted representation.

`mail/Imap.h` implements a bounded subset of
[IMAP4rev1](https://www.rfc-editor.org/rfc/rfc3501.html) and
[IMAP4rev2](https://www.rfc-editor.org/rfc/rfc9051.html). A positive
greeting and a separate CAPABILITY command must precede authentication.
Each pre-authentication capability list must name a supported revision
and `AUTH=PLAIN`. The client refuses `STARTTLS`, `LOGINDISABLED`,
preauthenticated sessions and other authentication paths. Only one
empty [SASL challenge](https://www.rfc-editor.org/rfc/rfc9051.html#section-6.2.2)
elicits a response. [PLAIN](https://www.rfc-editor.org/rfc/rfc4616.html#section-4)
relies on protection supplied by the underlying I2P route. Anyone
controlling either endpoint can recover the password.

1. [EXAMINE](https://www.rfc-editor.org/rfc/rfc9051.html#section-6.3.3)
   of the selected mailbox must supply FLAGS, EXISTS, a nonzero
   UIDVALIDITY and a tagged `[READ-ONLY]` completion. The client never
   sends SELECT or a read-write command. [Rev1](https://www.rfc-editor.org/rfc/rfc3501.html#section-6.3.2)
   also requires RECENT. A server offering both revisions stays in
   [rev1 mode](https://www.rfc-editor.org/rfc/rfc9051.html#appendix-A)
   because the client does not send ENABLE. With rev2 alone, the
   client requires PERMANENTFLAGS, UIDNEXT and an untagged LIST for the
   selected mailbox. A single legacy RECENT count is optional in rev2.
   The client does not issue LIST to discover or enumerate folders. Any
   LIST returned by EXAMINE accepts NIL or one quoted hierarchy delimiter
   and a bare or quoted mailbox name, with no extended data, trailing
   tokens or literals. Mailbox attributes reject `\Noselect`,
   `\NonExistent` and contradictory state. A returned mailbox must match
   the selected name exactly, except that INBOX remains case-insensitive.
   An empty mailbox skips FETCH. A nonempty one requires a
   complete `UID FETCH 1:* (UID RFC822.SIZE)` inventory. The number
   after the asterisk in a FETCH reply is a sequence number. The client
   checks each position once and requires strictly increasing nonzero
   [UIDs](https://www.rfc-editor.org/rfc/rfc9051.html#section-2.3.1.1)
   in sequence order. A supplied UIDNEXT must exceed every UID.
2. `mail/ImapWorkspace.h` binds a selection to its account, a composite
   listener-generation and canonical-mailbox identity, selected-mailbox
   UIDVALIDITY, UID and size. Reopening a selection or loading a page
   checks all those identities against a fresh inventory before
   requesting any content. A selection or header cache from another
   folder therefore fails even when the account and listener match. A
   renumbered UID can still match. A new UIDVALIDITY discards cache reuse
   on refresh and stops an old selection before the inventory request. A
   metadata-only scan never downloads headers or messages.
3. A refresh can reuse matching headers. An explicit page requests
   every eligible UID in one `BODY.PEEK[HEADER]` command.
   A read requests `BODY.PEEK[]` for one UID.
   [PEEK](https://www.rfc-editor.org/rfc/rfc9051.html#section-6.4.5)
   avoids setting the read flag. The only other selected-state
   operation is LOGOUT. There is no remote deletion, flag update,
   folder creation/deletion/rename/copy/move, APPEND, automatic retry or
   persistent mailbox state.
4. `mail/ChannelInput.h` consumes the exact
   [literal length](https://www.rfc-editor.org/rfc/rfc9051.html#section-4.3)
   from the same buffer as the surrounding lines. Literal data can
   include CRLF, dots or text resembling a tagged status. Before
   allocating, a full read requires the exact inventoried size. A
   header literal must fit both the message and header budgets and
   end at the first header separator. The UID can precede or follow
   the literal. The closing syntax, UID and tagged completion must all
   match. Partial sections, unexpected attributes and unsolicited
   mailbox changes abort the operation. Only a complete LOGOUT with
   BYE and the matching tagged OK releases a candidate to the UI.
   A truncated response code in BYE invalidates the logout.

## Reply suggestions

`Message::Parse` reads the original unfolded root fields separately
from the display headers. [RFC 2047 section 5](https://www.rfc-editor.org/rfc/rfc2047.html#section-5)
excludes encoded words from the address itself. No display decoding,
control replacement or truncation can turn a field into a recipient.
The parser recognizes a single literal `mail.i2p` address, the angle
bracket form and SusiMail's default label repeating the exact account.
An explicit `Reply-To` takes precedence in either header order. An empty
or unsupported value leaves the suggestion blank.

Reply All uses the [visible destination fields](https://www.rfc-editor.org/rfc/rfc5322.html#section-3.6.3).
It requires the selected account's exact spelling in To or Cc and a
distinct reply address. The client declines the entire suggestion if
either list is ambiguous, exceeds its display limit or contains an
unsupported address, or if the combined input exceeds 32 entries.
The Cc suggestion omits the account and reply address and removes
duplicates using ASCII case folding. Bcc and nested message headers
never supply suggestions. The user can edit the proposed fields before
reviewing the entire envelope and body.

## Sending and recovery

`mail/Smtp.h` validates the complete draft before issuing a command.
It accepts local account names with an optional `@mail.i2p` suffix.
Case variants of a repeated address are rejected across To, Cc and Bcc.
Every recipient gets an envelope command. Only To and Cc become public
headers, following [RFC 5322 section 3.6.3](https://www.rfc-editor.org/rfc/rfc5322.html#section-3.6.3).
The provider sees every recipient. The encoder uses UTC and a fixed
`EHLO localhost` greeting to avoid exposing a local time zone or hostname.

The client parses complete [SMTP replies](https://www.rfc-editor.org/rfc/rfc5321.html#section-4.2).
The greeting line of the EHLO response cannot grant a capability.
The [AUTH extension](https://www.rfc-editor.org/rfc/rfc4954.html#section-3)
must advertise LOGIN or PLAIN; LOGIN is preferred when both are offered.
Before each credential the client requires a
single-line 334 [challenge](https://www.rfc-editor.org/rfc/rfc4954.html#section-4).
It accepts a bare 334 as an empty challenge for compatibility. It
cancels a multiline challenge or noncanonical base64 with `*` and
discards the channel. An advertised [SIZE](https://www.rfc-editor.org/rfc/rfc1870.html)
limit applies to encoded headers, MIME content and CRLF, excluding the
SMTP terminator. The client checks the limit before authentication and
declares the exact size on `MAIL FROM` when supported. Each recipient
accepts a positive 250, 251 or 252 reply before DATA.

| Last event | Outcome |
|---|---|
| A recipient did not return 250 | Discard the channel before DATA. No subset is submitted. |
| The server did not invite a body with 354 | No message bytes are sent. |
| After 354, a write failed or the final reply was missing, malformed or unexpected | Delivery is unknown. Check independently before deciding whether to submit again. |
| A complete final 4xx or 5xx reply arrived | The server rejected the submission. |
| A complete final 250 arrived | The server accepted responsibility. A subsequent QUIT failure leaves that result intact. Delivery to the recipient remains unconfirmed. |

## Explicit draft copies

The terminal keeps its working draft in memory. `--drafts` selects a
separate private directory for user-initiated copies; Windows uses the
shared protected-DACL/reparse-checking private-storage backend for both
drafts and attachments. `SavedDraft` in `mail/StoreDrafts.h` rejects blind
copies, uncertain deliveries and OpenPGP modes. It checks sizes and editable text before writing to a new
leaf through `PrivateFile`. The 160 KiB limit includes file contents and
framing. A canceled or interrupted save can leave a published copy.
Check the directory before repeating the operation.

The reader checks the version, complete length-prefixed fields and
exact local account name. The terminal previews and installs the same
owned letter. A name match alone cannot establish provenance or delivery.
Every restored draft starts with the delivery lock set. Unlock, review
and SMTP submission remain separate decisions. The copy has no authority
to select a route, read another file, load keys or submit credentials.
For the format and retention rules see the
[terminal guide](../user-guide/mail/terminal.md).

`PrivateFile::List` exposes only sorted portable leaf names (at most 256)
from the configured drafts directory; the picker never follows a link or
trusts a name as provenance. `PrivateFile::HasStage` and, on Unix,
`PrivateFile::RemoveStage` handle an interrupted
`.openi2pd-mail.part`. Removal requires the pinned private root, a
regular file owned by the effective user, one link and mode `0600`;
symlinks, directories, shared or foreign entries are refused and no
published leaf is removed. The Windows shared backend exposes detection
and listing but has no leaf-delete primitive, so cleanup is a documented
manual step there. Staging cleanup never retries a save or changes a
draft's delivery lock.

## Local workspace state

`mail/AppWorkspace.h` keeps accounts, drafts, Sent copies, inbox metadata
and contacts in memory. Each account admits up to 64 contacts with a
bounded, display-safe optional label and a validated local `mail.i2p`
account. Contact insertion appends to an existing recipient field once,
case-insensitively, without granting routing or submission authority.
Forgetting an account or quitting erases its contacts.

Header and local-folder filters split the bounded query into
whitespace-separated terms; every term must match at least one local
field. The inbox searches only display headers already in memory; local
folders additionally search Bcc and attachment filenames without reading
attachment files. No filter triggers a network request or reads remote
content.

## Optional OpenPGP provider

The [terminal workflow](../user-guide/mail/openpgp.md) requires both
`I2PD_BUILD_MAIL` and `I2PD_WITH_OPENPGP`. The provider is separate
from the router and from the Android reader. A build without it still
supports plain mail. `--openpgp DIR` is absent from that build. On Windows
GPGME 2.3.1+ is discovered from pkg-config or a supplied prefix; the current
Windows binding runs the same offline/no-passphrase provider inside the
standalone mail process rather than a separate helper process, so it does
not yet provide POSIX-equivalent process isolation. Account homes still use
the protected private-directory contract and manual Windows validation is
pending.

Use a maintained [GPGME](https://www.gnupg.org/download/) 2.x release
from 2.3.1 with the OpenPGP engine. The compatibility path for a
patched 1.x distribution package from 1.18 requires an explicit
`I2PD_GPGME_BACKPORT` decision. Check both the development and runtime
packages against the vendor's current maintenance information, including
[Ubuntu](https://ubuntu.com/security/CVE-2026-129975) or
[Debian](https://security-tracker.debian.org/tracker/CVE-2026-129975)
revisions. The public import path also requires GPGME 1.24 or newer
and engine support for the requested import restrictions.

The application requests a local key listing and
[offline mode](https://www.gnupg.org/documentation/manuals/gpgme/Offline-Mode.html).
It requires a GnuPG 2.x engine from 2.2 that accepts those settings.
It rejects per-account `gpg.conf`, `options`, `common.conf`,
`gpg-agent.conf` and `dirmngr.conf` overrides. Key lookup and ownership
remain separate from router identities, OTR profiles and attachment
exchange. There is no passphrase input path in the mail protocol.

1. On POSIX desktop builds, single-threaded terminal startup forks
   `OpenPgpWorker` when requested. The helper closes inherited
   descriptors, drops its terminal, replaces the environment and owns a
   private Unix socket. The proxy admits one account at a time.
   Operations carry a bounded payload, a sequence number and an
   operation type. No private-key export, shell operation or arbitrary
   file request exists. On Windows there is no helper process: the
   standalone `i2pd-mail` binary runs the offline local GPGME provider
   in-process with the same account-home, payload, explicit-fingerprint,
   offline, no-pinentry and 30-second cancellation-deadline checks. That
   weaker process-isolation boundary is documented in the Windows guide and
   platform pages.
2. On POSIX the helper validates the account home and opens a fresh
   provider for each operation. In dynamic Linux x86-64 and arm64 builds
   it also requires `close_range` and the local-socket supervisor
   filter. OpenBSD uses `closefrom`. The helper needs to start the
   installed GnuPG engine. It does not claim a network-denying OpenBSD
   pledge. The terminal and helper have the same UID. This design limits
   accidental sharing of descriptors and provider objects. It cannot
   protect against every process running under the same account. The
   Windows in-process binding keeps the private-home and provider
   validation but does not gain that separate-process boundary.
3. `Smtp.h` prepares the private envelope and a separate MIME entity.
   `PgpMime.h` matches the plan to every recipient in order, binds a
   signer to the mailbox and protects the exact entity. The emitted
   formats are [RFC 3156](https://www.rfc-editor.org/rfc/rfc3156.html)
   detached signatures, multipart encryption and combined signing and
   encryption. The UI confirms full primary fingerprints. GPGME
   checks each key again before use. The SMTP job receives prepared
   bytes only after that operation succeeds.
4. Opening a protected message uses the received bytes, separate from
   the unverified preview. The reader renders one bounded inner entity.
   A valid signature, key trust and the displayed sender are separate
   facts. The signed digest labels accepted here are `pgp-sha256`,
   `pgp-sha384` and `pgp-sha512`. Inline armor and arbitrary nested
   protection are outside this interface. The size limit includes
   armor and wrappers.

`test-mail-pgp-mime` isolates framing and envelope decisions.
`test-mail-pgp-worker` uses a local test provider for process boundaries.
`test-mail-openpgp` uses a temporary identity and isolated keyring
with the system provider. These are separate from cross-client
interoperability evidence.

## MIME and resource limits

`mail/Mime.h` keeps display headers, a text body and opaque attachment
bytes separate. Plain text takes priority over an HTML alternative.
The HTML fallback extracts text without loading resources or executing
scripts. It omits tags, attributes, comments and selected non-body elements.
Safe `http`, `https` and `mailto` anchor targets are retained as visible
bracketed text and are never opened automatically. It does not evaluate CSS.
Hidden text can therefore be visible. The client filters terminal controls
after decoding. Sender names and addresses remain unverified display text.
Valid messages with headers and an empty body, including zero-octet POP3
responses, remain readable.

An attachment name is a display hint. The protocol layer never uses it
as a path. Any export needs a separately chosen destination and explicit
user action. See [RFC 2183 section 2.3](https://www.rfc-editor.org/rfc/rfc2183.html#section-2.3).

| Resource | Native protocol limit |
|---|---|
| Maildrop | 1,024 messages, UIDLs of 1–70 printable non-space ASCII bytes |
| POP3 greeting and status lines | 510 printable ASCII bytes before CRLF |
| POP3 multiline data | 2,048 bytes per line before CRLF, 256 for each capability |
| IMAP control lines | 2,048 printable UTF-8 bytes before CRLF, up to 64 capabilities of 256 bytes each |
| IMAP mailbox | 1,024 rows, 32 untagged EXAMINE responses, 12 headers per page |
| IMAP folder operand | 256-byte display UTF-8, quoted/escaped, 1,024-byte wire/quoted bound, no literals |
| IMAP header literal | 16 KiB plus the four-byte separator, within the message size |
| SMTP reply | 32 lines of up to 510 bytes before CRLF |
| Wire message | 256 KiB including headers and line endings |
| Each header block | 16 KiB before the separator, 100 physical lines, 998 bytes per line |
| MIME tree | 32 parts including the root, four levels below the root |
| Display metadata | 1,024 bytes per header value, 128 bytes per attachment label |
| Outgoing text | 512 UTF-8 bytes for the subject, 16 KiB for the body before newline conversion |
| Outgoing recipients | 32 total, 2,560 input bytes per list |
| Outgoing files | 28 files, 128 KiB combined before base64 encoding (the signed MIME tree limit reserves the outer root and signature leaf) |
| Local workspace | 4 accounts, 64 contacts per account, 64-byte contact labels, 8 drafts and 8 Sent copies per account |
| Private-file picker | 256 portable leaf names per configured private directory |

The [SusiMail comparison](../compatibility/mail.md) identifies format
differences and the limits of the current interoperability evidence.
