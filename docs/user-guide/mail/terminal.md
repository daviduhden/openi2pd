<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Mail in a terminal

Use the optional `i2pd-mail` program in a private UTF-8 terminal on Unix.
For the native Windows console client, see the
[Windows mail guide](windows.md); the protocol and review rules are shared.
Configure the [mail client tunnels](../tunnels.md#optional-local-mail-client)
for the services you use. Run the program as the same user as the router.

```text
i2pd-mail [[--socket PATH] [--imap DESTINATION.i2p [--imap-folder NAME]]
           | --trust-external-tunnel]
          [--attachments DIR] [--drafts DIR] [--openpgp DIR]
          [--keymap default|vi|emacs] [--lang en|es|ru|zh-Hans]
```

By default the program locates the local router's console socket.
Use `--socket` with an absolute path to select a different socket.
It checks each listener with the router before and after connecting.
If the check fails, inspect the router, socket and tunnel settings.
The client has no automatic fallback. By default it reads from Postman
with POP3 and sends through Postman SMTP.

Use `--trust-external-tunnel` only when you have deliberately configured
and verified an external I2P router, such as I2P Java. This mode skips
the native listener check. You must establish who owns both ports and
where each tunnel leads. Another program on the same host could take
an unused port. Verify these mappings before entering credentials.

| Service | Local listener | I2P destination and port |
|---|---|---|
| POP3 by default | `127.0.0.1:7660` | `pop.postman.i2p:110` |
| IMAP with the native router only | `127.0.0.1:7661` | The destination from `--imap`, port 143 |
| SMTP | `127.0.0.1:7659` | `smtp.postman.i2p:25` |

The provider receives recoverable credentials. The program adds no
TLS. Supported builds offer [OpenPGP](openpgp.md) for individual
messages with `--openpgp DIR`. The password prompt accepts 1–128
printable ASCII characters and clears after two minutes. It hides
the password and asks again for each transaction. Never put a
password on the command line.

## Choose a read-only IMAP inbox

If you have a separate IMAP provider on I2P, verify its destination
independently. Configure an ordinary `client` tunnel on port 7661 as
shown in the [tunnel example](../tunnels.md#optional-local-mail-client).
Replace the example destination in both places with the same lowercase
I2P name or canonical Base32 address.

```text
i2pd-mail --imap imap.example.i2p
```

This selects IMAP for every inbox until you quit. It requires the
native router's listener check. You cannot combine it with
`--trust-external-tunnel`. A failed IMAP request never tries POP3.
Omit `--imap` the next time you start the program to return to POP3.

To read one mailbox other than INBOX, add `--imap-folder NAME`:

```text
i2pd-mail --imap imap.example.i2p --imap-folder Archive/2026
```

`NAME` is a UTF-8 display name of at most 256 bytes. It may contain
spaces, `/`, quotes, backslashes, `&` and non-ASCII characters; the
client escapes quotes and backslashes and encodes IMAP4rev1 names with
modified UTF-7. Empty names, invalid UTF-8, control characters,
bidirectional format overrides, leading or trailing spaces and the
wildcards `*` and `%` are rejected. The client always sends read-only
EXAMINE, never SELECT or any folder/flag write. The option requires
`--imap`, is accepted once and cannot be used with
`--trust-external-tunnel`. The folder is fixed until you quit; there is
no interactive folder picker or LIST discovery, and you must restart
the program to switch folders. The selected name appears in the inbox
title and password prompt. Check it before entering the password.

The server must offer IMAP4rev1 or IMAP4rev2 and SASL PLAIN over
the protected I2P route. The client refuses servers advertising
`STARTTLS` or `LOGINDISABLED`. It has no TLS negotiation. See the
[required mailbox responses](../../architecture/mail.md#read-only-imap)
if a server rejects or incompletely answers a request. The client
never creates, leaves, deletes, renames, copies or moves remote
folders and never changes flags or stores drafts on the server.

Check the destination in the **IMAP password** prompt before typing. Use only a
password for that provider. A changed address book entry can send the
same name to another destination.

Sending still uses Postman SMTP and requires a **separate password
prompt**. The account name doubles as the IMAP login and the local
part of the Postman sending address. Only submit mail if you control
that Postman account. Never enter your IMAP password at the SMTP prompt
or your Postman password at the IMAP prompt.

## Accounts and folders

Press **a** and type the account name without `@mail.i2p`. The client
can hold four accounts. Select one with the arrow keys. You can also
start with **r** or **w** and enter the account when asked.

| Key on the account screen | Action |
|---|---|
| Enter | Show the last inbox list or request a first scan. |
| l | Refresh the list with headers for up to 12 newest messages. |
| m | Refresh numbers, sizes and available IDs without requesting headers. |
| r | Read by number. Submit a blank field to read the newest message. |
| w | Start a draft. |
| d, s | Open Drafts or Sent. |
| c | Manage this account's in-memory contacts. |
| e | Check and remove interrupted staging files in configured private directories. |
| x | Forget the selected account and its in-memory mail after confirmation. |
| ?, F1 | Show keyboard help. |
| q | Quit. If drafts remain, review the discard question first. |

Each account holds up to eight drafts, its last eight accepted
messages and up to 64 contacts. Quitting discards accounts, lists,
drafts, Sent copies and contacts from memory. You can
[save a separate draft copy](#save-and-reopen-a-draft) before quitting.
Sending never creates a folder on the server. Reading leaves the remote
messages in place. The Drafts and Sent screens are local in-memory
folders; the selected IMAP folder is a separate read-only remote
mailbox.

## Contacts

Press **c** on the account screen to open its contact list. Press **a**
to enter an optional display name and an account without `@mail.i2p`.
The client validates both fields and rejects control characters. Entering
an existing account with different letter case updates its display name
only. Press **x** and confirm to remove the selected contact. Contacts
stay in memory only and disappear when you forget the account or quit;
no address book file is written.

In a draft, highlight To, Cc or Bcc and press **c** to select a contact.
The client appends the account once and refuses duplicates. Contacts
never supply a route, password or delivery authority. Check recipients
before sending.

## Read and search

The inbox shows the newest rows first. A dash means that the row has
no display headers. If a POP3 server cannot provide headers separately,
a header scan may retrieve complete messages. Use **m** for a smaller
request. Lists support up to 1,024 messages. Reading a message requires
its complete wire size to fit in 256 KiB.

Press **/** to filter the headers already in memory. An empty filter
restores all rows. Split terms with spaces or tabs; every term must
match at least one field, in any order. Search ignores case for ASCII
letters. The inbox searches From, Subject, Date, To and Cc. In Drafts
and Sent the filter searches Subject, To, Cc, Bcc, body and attachment
filenames without reading files from disk. Press **Enter**
to open a row. POP3 checks the selected account, number, unique ID
(UIDL) and size in a new session. A listener change on the native
router also invalidates the selection. Refresh and select again if
the mailbox changed.

IMAP opens only the read-only INBOX or the single mailbox selected by
`--imap-folder`. Reading keeps messages on the server and asks the
server to leave the read flag unchanged. The client checks the account,
listener generation, selected mailbox, mailbox identifier
(`UIDVALIDITY`), message UID and size in a fresh session. Message
numbers can change. Non-INBOX mailbox names are case-sensitive; server
aliases or normalized names are rejected if they differ from the
configured spelling. If the server reports `\Noselect` or
`\NonExistent`, the selection fails.

With an IMAP list or a POP3 list with UIDL, typing a number at **r**
performs the same checks as pressing **Enter** on that row. Refresh
before entering a number outside the list. Without a list, **r** uses
the current numbering. A blank field always requests the current
newest message.

To see older headers, highlight a row and press **h**. The client
checks the selected message and up to eleven older neighbors in a
fresh session. This works after **m** with IMAP or with POP3 and
UIDL. IMAP fetches only header sections. POP3 can download whole
messages when the server lacks header support.
On success, the new group replaces the previous headers, clears the
filter and leaves the cursor on the same message. The group follows
mailbox order even when a filter is active. Move to the first row
below the group and press **h** again to continue.

If a POP3 server rejects the capability request, the client tries UIDL
directly. If UIDL is unavailable, use **r** deliberately. A number can
refer to a different message in another session. Canceling the number
prompt abandons the request. Entering `0` is invalid.

Scroll with the arrow keys, Home, End, Page Up and Page Down. In a
message, **/** searches the displayed text and **n** looks again from
the next line. Press **q** to close. When only HTML is available the
client extracts text. It never follows links or loads remote content.
Extracted text can include words hidden in the original rendering.

Press **r** in a message to reply, **R** to reply to all or **f** to
forward. Check the recipients yourself. All sender and destination
headers are unverified. A single local Reply-To address may appear as
an editable suggestion. When Reply-To is absent, the client can use
From. It recognizes `user@mail.i2p`, `<user@mail.i2p>` and the SusiMail
form `user <user@mail.i2p>`. For other forms, type the address yourself.

**R** proposes the remaining visible To and Cc recipients as Cc.
Check both fields before sending. The client omits your account,
duplicates and blind copies. Replying to everyone can reveal that you
received a blind copy, so **R** requires your exact account in To or
Cc. It also requires a distinct reply address and a complete list of
up to 32 recognized local addresses across To and Cc. If a list is
ambiguous or clipped, use **r** and enter any copies yourself.

Replies and forwards quote only the displayed text. To send a file,
attach it separately. If the full quotation or subject exceeds the
draft limits, start a new message with **w**.

## Write and review

1. Press **w**. Enter comma-separated accounts with or without
   `@mail.i2p`. Add an optional subject and enter the body one line at a
   time; either may be empty. Enter a single dot on its own line to finish.
2. Select To, Cc, Bcc, Subject or the message body and press **Enter**
   to edit. In the body, **i** inserts above the selected line, **a**
   appends, **Enter** edits one line and **x** removes it. To include a
   literal dot line, edit an existing line to contain just the dot.
3. Use **v** to preview or **q** to keep the draft. Uppercase **D**
   asks to discard it. Bcc addresses appear in your private review.
   The provider receives them in the SMTP envelope. The message headers
   and the local Sent copy omit them. When the cursor is on To, Cc or
   Bcc, press **c** to append a validated in-memory contact.
4. If you enabled OpenPGP, press **p** to choose protection for this
   draft. The default is plain mail. Encrypted submissions leave no
   local Sent copy.
5. Press **s**. Review the sender, all recipients, files, subject and
   body. Press **Enter** for each page. Page Up goes back. Resizing
   restarts the review. Type the indicated affirmative letter on the
   final page and press **Enter**, then enter the password. A pasted
   confirmation is invalid.

The limits are 32 recipients across all fields, 512 UTF-8 bytes for
the subject, 4,096 bytes per edited line and 16 KiB for the body
including line breaks. Repeated recipients and external domains are
rejected. At least one recipient is required; the subject and body may
be empty.

## Save and reopen a draft

By default the terminal keeps drafts in memory. To work on a message
across sessions, choose an existing private directory for draft files.
Use an absolute path, mode `0700` and the same owner as the mail client.
Follow the [file and path rules](#save-or-attach-files). Keep the
draft, attachment and OpenPGP directories separate, with none inside
another. Do not change their locations or mounts during a session.

```sh
i2pd-mail --drafts "$HOME/private/mail-drafts"
```

**A saved copy is unencrypted.** It contains the account name, To,
Cc, subject, body and all attached filenames and bytes. Use this
feature only on a trusted local filesystem. Keep sensitive details out
of filenames. The client refuses to save a draft with Bcc recipients,
an OpenPGP policy other than **Plain mail** or an unresolved delivery
status. Recipient lists can be empty. Every entered address must be
valid. The subject and body can still be empty.

1. In the editor, press **b**. You can also press **d** from the
   account list, highlight a draft and press **b**. Choose a new
   filename. Review the path, sender, recipients, file names and
   sizes, subject and message before confirming. The review does
   not show binary file contents. A save never replaces an existing
   file. Use another name for a later version.
2. To resume, start the client with the same directory, select
   the exact account including case and press **d**, then **o**.
   This also works in an empty Drafts folder. The client lists visible
   private filenames (sorted, up to 256); select one, confirm the
   read and check the copy before restoring it. The client adds the
   reviewed contents as a new draft. It never uses the stored
   attachment names to look up other files. Files whose names are not
   portable local names, including `.openi2pd-mail.part`, are not
   listed.
3. Every restored draft starts **locked**. The saved file cannot
   tell you whether this message has already been sent. Check
   independently, then press **s** to review and unlock. This
   first action leaves the draft in the editor. Sending requires
   another **s**, a fresh review and a password.

Sending, changing the protection policy, discarding the draft,
forgetting an account and quitting all leave the saved copy intact.
Remove old copies yourself when you no longer need them. After an
interrupted save, press **e** on the account screen to check the
configured draft and attachment directories. On Unix, after
confirmation, the client removes a `.openi2pd-mail.part` entry only
when it is a regular file owned by you with one link and mode `0600`.
It refuses a symlink, directory, shared or differently owned file
and never removes a published file. On Windows the entry is reported
for manual removal. Inspect both the chosen name and
`.openi2pd-mail.part` before trying again.

### Draft file format

Version 1 is the first local draft format. The client never imports
mailbox caches or SusiMail files automatically. It rejects unknown
versions and trailing data. The file has no signature or integrity
protection. Restore only copies you trust.

- A record starts with the ASCII line `openi2pd-draft 1` and one LF.
  Each number consists of one to six decimal digits followed by a
  colon. Only zero itself can start with zero. Each field consists
  of a byte count and exactly that many bytes.
- The first five fields are the account without `@mail.i2p`, To,
  Cc, subject and body. Text is UTF-8. Each body line ends in LF.
  The account limit is 64 bytes, and To and Cc each allow 2,560
  bytes. The [editor limits](#write-and-review) apply.
- A number gives the attachment count. Each attachment consists of
  a filename field and an opaque data field. The complete file must
  fit in 160 KiB. The [attachment limits](#save-or-attach-files)
  still apply. The record has no password, Bcc, key, policy or
  delivery status field.

## Save or attach files

Attachment exchange is off by default. To enable it, pass `--attachments`
with the absolute path of an existing directory owned by your user
with permissions `0700`. Use a private local filesystem, trusted parent
directories and a path without symlinks, trailing slash or dot components.
Filenames must start with an ASCII letter or digit. The remaining
characters may include letters, digits, dots, underscores and hyphens.
Use at most 128 characters and no final dot.

- In a draft press **a**, type a local filename and confirm the path.
  The file must be a regular file owned by you with a single link and
  permissions `0400` or `0600`. The draft holds a copy of the bytes.
  The recipient sees the filename. Select a file and press **x** to
  remove it. Attach up to 28 files totaling 128 KiB before encoding.
- In an open message press **x**, select a file and press **Enter**.
  Choose a new local filename and review the destination. The received
  name is only a display label. The client creates a private file and
  never replaces an existing name. It does not open a viewer. Treat
  every received file as untrusted.

If the save was interrupted, check the directory before trying again.
An interrupted write can leave a private `.openi2pd-mail.part` file.
Press **e** on the account screen to detect it in the configured
draft and attachment directories and, on Unix after confirmation,
remove only a private regular staging file. A filesystem error after
publication can leave the destination in place. The client never
retries a write automatically.

## Input and recovery

All three keyboard profiles retain the same action letters and arrow
keys. Vi adds **j**, **k**, **g** and **G**. Emacs adds **C-n**,
**C-p**, **C-a** and **C-e** for moving in lists. Use **C-g** to
cancel a field or prefix. Vi fields start in insert mode and Esc first
returns to normal mode. Confirmation fields use the selected profile too.
All editable mail fields are treated as sensitive and disable copy and undo
history.
Use a terminal with [bracketed paste](../tui/terminal-compatibility.md).
Without delimiters, pasted text arrives as ordinary keys. After a
rejected entry, press Delete to reset the field or cancel it.

**Esc** during a transaction requests cancellation. A network operation
has a 45-second deadline. A file operation can wait for the local
filesystem. Moving or discarding a message clears its owned metadata,
body, attachment labels and bytes and protected MIME bytes from native
storage; this does not erase saved draft files, exported attachments,
terminal scrollback or copies already sent. Canceling cannot recall mail
that has already been accepted.
If delivery is unknown, the draft shows **!** and stays locked. Check
independently before pressing **s** to review and unlock it. Sending
again requires a separate review and password. The client never retries
automatically. Server acceptance does not prove recipient delivery.

See the [transaction and MIME limits](../../architecture/mail.md) and
[SusiMail comparison](../../compatibility/mail.md).
