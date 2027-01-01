<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Mail compatibility with SusiMail

The comparison uses [I2P Java 2.14.1](java-i2p.md), commit
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. The two clients submit
messages to an SMTP service and retrieve them from a POP3 service; the
native client can alternatively read a configured IMAP mailbox as
described below.
Neither client acts as the other client's mail server. The table
describes the native C++ protocol layer. Android has a separate client.

The optional [read-only IMAP mode](../user-guide/mail/terminal.md#choose-a-read-only-imap-inbox)
is a desktop client feature (Unix and the statically reviewed Windows
client) for a separately configured I2P provider. It makes no assumption
that Postman offers IMAP. `--imap-folder NAME` can select one custom
mailbox instead of INBOX for the whole run, always through read-only
EXAMINE. This is neither SusiMail folder/cache import nor remote folder
management: there is no folder picker, LIST discovery, CREATE, DELETE,
RENAME, COPY, MOVE, APPEND or flag update. SMTP submission still uses
Postman. See the
[IMAP transaction limits](../architecture/mail.md#read-only-imap) for
folder-name validation, encoding, capability, authentication and message
selection requirements and the
[Windows mail guide](../user-guide/mail/windows.md) for private-file and
provider differences. Windows runtime evidence remains pending.

## Message exchange

| Direction | Producer | Consumer and limits |
|---|---|---|
| Native to SusiMail | `mail/Smtp.h` writes UTC dates, folded UTF-8 B words, base64 text and optional multipart/mixed files. | Java `Mail` reads headers, `encoding/HeaderLine` decodes words and `MailPart` reads MIME structure and attachment labels. Compare subject scalars, CRLF and decoded file bytes separately. |
| SusiMail to native | Java `WebMail` builds a UTF-8 quoted-printable text part. `SMTPClient.writeMail` emits multipart delimiters and filenames. | `mail/Mime.h` reads plain text, multipart alternatives and mixed files. It favors the extended filename over the ASCII fallback. A named inline file remains an attachment. |
| Either client to the provider | Both use EHLO. SusiMail uses AUTH LOGIN; the native client uses advertised LOGIN or PLAIN. Each address, including Bcc, belongs to the SMTP envelope. | The native client sends commands sequentially and accepts positive 250, 251 or 252 recipient replies before DATA. It neither follows forwarding suggestions nor sends a partial set. |
| Provider to either client | A POP3 server supplies numbered messages, optional unique IDs and optionally header-only responses. | Java `pop3/POP3MailBox` associates UIDLs with current numbers and deletes downloaded messages by default unless configured to leave them on the server. The native client rechecks selections, rejects duplicate IDs and never issues DELE. |

The Java sources are in the pinned
[SusiMail application](https://github.com/i2p/i2p.i2p/tree/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/apps/susimail/src/src/i2p/susi/webmail).
See the [native transaction model](../architecture/mail.md) for sizing,
route trust, privacy and handling an uncertain SMTP outcome.

## Format differences

- The native terminal can probe UIDL and TOP when the server rejects
  CAPA. A successful capability list without UIDL does not grant
  stable selections. With UIDL, both **Enter** and an explicit number
  from the loaded list require the same account, ordinal, ID and size
  before downloading a message.
- SusiMail checks the SMTP challenge reply codes. The native client
  also checks each 334 challenge for a single line of canonical base64
  before sending the corresponding credential. Both accept an empty
  challenge.
- The terminal's **Reply all** action requires the selected address
  in the original To or Cc list. It accepts a limited set of local
  mailbox forms. An ambiguous address or incomplete list stops the
  operation. Review the recipients before sending.
- Java's composer requires a To address. The native encoder also accepts
  an envelope containing only Cc or Bcc addresses. It accepts comma-separated
  account names at `mail.i2p`. It rejects display names, quoted local parts,
  external domains and duplicates in outgoing lists. Blind recipients
  never become message headers.
- The native ceiling is 256 KiB on the complete encoded message.
  SusiMail's `SMTPClient.DEFAULT_MAX_SIZE` is 10 MiB. A message accepted by
  the provider can exceed the native retrieval limit.
- The native reader handles UTF-8, US-ASCII and ISO-8859-1 text. Unlabeled
  text must be valid UTF-8. It decodes whitespace-separated
  [RFC 2047](https://www.rfc-editor.org/rfc/rfc2047.html) B and Q words.
  Unsupported encoded words remain literal. Raw text display is subject
  to terminal control filtering and field length limits.
- Native [MIME transfer decoding](https://www.rfc-editor.org/rfc/rfc2045.html)
  accepts 7bit, 8bit, base64 and quoted-printable. Multipart parsing uses
  [RFC 2046](https://www.rfc-editor.org/rfc/rfc2046.html) delimiters.
  Encapsulated messages remain opaque. A single
  [RFC 2231](https://www.rfc-editor.org/rfc/rfc2231.html) extended filename
  and contiguous numbered continuations (for example `filename*0*` and
  `filename*1*`) are supported for attachment labels. Continuations must
  start at 0, be contiguous and not mix encoded and literal parts, and a
  single and continued form cannot coexist. A filename continuation remains
  a display label and never supplies a path.
- Native message ownership cleanses owned metadata, body, attachment labels
  and bytes, and the protected MIME wire image when moving or discarding a
  message. This is in-memory hygiene; it does not erase saved drafts,
  exported files, terminal scrollback or copies already sent. POSIX staging
  cleanup of a private single-link `0600` `.openi2pd-mail.part` file and the
  Windows manual-removal rule remain as described under local drafts.
- A POP3 server that reports approximate octet counts, adds text after
  numeric fields, or repeats a UIDL for identical messages can fail the
  native checks. A server without UIDL cannot support a verified selection
  across sessions. This client has no remote deletion operation.
- IMAP folder selection is opt-in at startup, not an interactive picker.
  The folder operand is a bounded UTF-8 display name; IMAP4rev1/dual
  sessions use modified UTF-7, IMAP4rev2-only sessions use UTF-8, and
  both forms are quoted and escaped. Non-INBOX names are matched
  case-sensitively and server aliases or normalization are rejected.
  Server `LIST` attributes for `\Noselect`/`\NonExistent`, folder
  mutations and literal mailbox names are outside the supported subset.

## Local drafts

SusiMail keeps drafts in its local mail cache. The optional desktop
`--drafts` files (Unix and the statically reviewed Windows client) belong to
OpenI2Pd. They carry plaintext fields and
attachment bytes in a private record format. Neither client imports
the other client's draft store. The saved-draft picker lists only
validated portable leaf names, local filters accept multiple terms,
and Unix staging cleanup can remove a private regular
`.openi2pd-mail.part` after confirmation; Windows reports it for manual
removal. Compare delivered MIME and SMTP
envelopes separately from local account and folder operations.

In-memory contacts and multi-term local search are native workspace
features; the pinned SusiMail source has no equivalent address book in its
web client. SusiMail's folder/cache layout is not imported, and no
background connection is opened for search or recovery. The native Android
client also reduces HTML to safe plain text with visible sanitized links.

## Evidence

The source comparison and synthetic cases in `tests/test-mail.cpp`
cover different boundaries. The cases model SMTP negotiation and lost
acknowledgments, mailbox changes, header decoding and a native draft
read back through a scripted POP3 channel. They contain no live accounts
and perform no network or file operations.

`tests/test-mail-imap.cpp` uses scripted byte streams and the native
input buffer. It covers fragmented literals, capability refusal,
rev1 and rev2 EXAMINE responses, renumbering, mailbox replacement,
header refresh, incomplete or malformed logout,
custom mailbox EXAMINE with quoting, escaping and modified UTF-7,
IMAP4rev2 UTF-8 names, unsafe-name rejection, mismatched or malformed
LIST responses, mailbox-bound selection checks,
and a native MIME draft with a binary attachment. Its wire allowlist
contains only capability, PLAIN authentication, EXAMINE, UID FETCH,
PEEK and LOGOUT; any write command fails the scripted channel assertion.
These fixtures
provide no evidence of a live IMAP service or a SusiMail exchange.

`tests/test-mail-workspace.cpp` additionally covers bounded contacts,
multi-term inbox and local-folder search, saved-file listing, and
staging cleanup including symlink and wrong-mode refusals. These are
local fixtures only; no live account, network or Windows runtime
evidence is claimed.

The [optional OpenPGP provider](../architecture/mail.md#optional-openpgp-provider)
(POSIX helper or the statically reviewed Windows in-process binding) is an
additional PGP/MIME path. Compare outer header delivery with
SusiMail separately from decryption and verification in a compatible
OpenPGP client. A successful provider round trip cannot demonstrate
that a remote mailbox preserved signed bytes.

Two-way exchange with SusiMail remains unverified. It requires isolated
mail services and synthetic accounts. In each direction compare the
envelope, absence of Bcc in the delivered message, decoded headers,
body, attachment lengths and exact file bytes. A successful SMTP
acceptance alone cannot establish POP3 retrieval or message fidelity.
