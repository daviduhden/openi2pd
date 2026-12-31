<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Read and send I2P mail on Android

These steps describe the development version of openi2pd. Start the
router and wait for its control service. Open **More → I2P mail**
with an existing Postman account. The mail screen handles one account
at a time. It does not create an account or check mail in the background.

## Set up the tunnels

Verify both Postman destinations through a trusted channel. Check the
[local address book](../android/router.md#check-an-address-or-mail-tunnel)
before entering a password. A local name can point to a different
destination after an address book change.

| Selection | Profile | Local listener | I2P service |
|---|---|---|---|
| Read mail (POP3) | `ADMailRead` | `127.0.0.1:7660` | `pop.postman.i2p:110` |
| Send mail (SMTP) | `ADMailSend` | `127.0.0.1:7659` | `smtp.postman.i2p:25` |

1. Select **Mail tunnels** and choose the service you need. Check the
   local port, destination and I2P port against the table. Other apps
   on this device may reach the local listener.
2. Choose **Save tunnel** and confirm the change. Repeat for the other
   service if needed. The router keeps the profiles in private storage,
   uses transient keys and starts the tunnels automatically on load.
   The shortcut leaves custom configurations in place. Resolve any
   conflicts before using mail.
3. Check and apply the [tunnel reload preview](../android/router.md#manage-tunnels)
   or restart the router. If a change is queued, check the service
   status before trying again. A local listener can be running while
   the remote service is unavailable.
4. Return to **I2P mail** and select **Enable mail for this session**.
   Enter the account name without `@mail.i2p` and tap **Open mailbox**.
   This opens the local controls. Each read or submission asks for the
   password separately.

Account names can contain 1–64 ASCII letters, digits, periods,
underscores or hyphens. A period cannot be first, last or adjacent
to another period. The same rules apply to recipient names.

The mail screen and its dialogs ask Android to block screen capture
even when the general screen protection preference is off. This setting
does not cover the system file picker, keyboard or document provider.

The client asks the router to check the running tunnel before and
after connecting to the numeric loopback address. A failed check ends
the operation. There is no system DNS lookup, external proxy or direct
connection to the provider. The provider can recover your credentials
and read the messages. This client adds no TLS or end-to-end encryption.
Passwords must contain 1–128 printable ASCII characters.

## Browse the inbox

Tap **Load inbox** and confirm the account. A page shows up to 12
messages, newest first. The mailbox limit is 1,024 messages. The
client requests headers separately when the server supports `TOP`.
Otherwise the list shows numbers and sizes. Browsing never requests
the message body.

- Use **Older messages** or **Newer messages** for another page.
  The client checks the count and size of every entry and compares
  all available unique IDs, including those outside the requested
  page. If the check fails, load the inbox again.
- Tap a row to read it. When the server supplies stable IDs, selecting
  a row or typing its number checks the same account, tunnel generation,
  position, unique ID and size again. A mismatch stops the read.
- Without stable IDs, enter the current number and tap **Read mail**.
  The same number can refer to a different message on the next visit.
  A blank field requests the newest message in a fresh session.
- Use **Next page** and **Previous page** for long messages.
  **Back to inbox** closes the message. Mail stays on the server.

The complete encoded message must fit in 256 KiB. Only a plain text
body and the first supported text attachment can be shown or saved.
The client does not render active HTML, follow links or fetch remote images.
HTML parts are reduced to plain text; safe `http`, `https` and `mailto` link
targets remain visible in brackets and are never opened automatically. An
HTML-only message with no visible text or supported attachment cannot be opened.
Messages enclosed in a MIME digest stay out of the displayed body
and any reply or forward.

## Write and review

Choose **Compose**. Enter up to 32 distinct accounts across **To**,
**Cc** and **Bcc**. Separate accounts with commas. You can include
`@mail.i2p` or omit it. Other domains and display names are rejected.
Blind copies go in the SMTP envelope and appear in your private review.
They stay out of the delivered message headers.

**Reply** and **Forward** quote the displayed text without attachments.
A reply may suggest a single local address from Reply-To or From.
Check the recipient yourself. Sender details can be forged. If the
address is ambiguous, enter the recipient manually. Use **Compose**
for a shorter message if the full quotation exceeds the limits.

The subject and body are required. The subject limit is 512 UTF-8 bytes
and the body limit is 16 KiB. Some characters take several bytes.
Tap **Send mail**, review the sender, all recipients, subject, file
and message, then enter your password and confirm.

**Mail accepted by server** confirms submission. Delivery to recipients
can still fail. If confirmation is missing, the draft stays locked.
Check independently whether the provider accepted it before choosing
**Review unconfirmed submission**. Unlocking the draft only enables
editing. Another submission needs a new review and password.

## Keep or discard a draft

**Save draft for this session** moves the current draft and its file
to **Drafts**. Store up to eight drafts. Open a draft to move it back
to an empty editor. Save or discard the current draft first. To free
a slot while writing, choose **Discard draft** beside a saved draft
and confirm its number and subject. This leaves the editor intact.
Switching between **Inbox**, **Compose** and **Drafts** also keeps
the editor contents.

**End mail session** discards all local drafts, attachments and mailbox
details. Leaving this screen or recreating it, including on some rotations,
can also discard them. There is no persistent mail cache or Sent folder.
Stopping the screen cancels active work. A cancellation cannot recall an
accepted message.

Ending a mail session leaves the listeners configured. To remove one,
open **Mail tunnels**, choose the service and confirm **Remove tunnel**.
This can interrupt an active connection. Repeat for the other service
if needed. Review and apply the tunnel reload or restart the router.

## Exchange a text file

The picker requests local documents. Use **Select text file** for a
single nonempty UTF-8 document up to 64 KiB. Check the document
provider in openi2pd before confirming. The picker must grant access
to that document. The mail client does not ask for a directory or
keep a permanent grant. The file may contain LF or CRLF line breaks.
The client rejects control and format characters, tabs and the less-than sign.
The recipient sees `attachment.txt`. To select a different file, use
**Remove attachment** to remove the draft copy first.

Use **Preview text attachment** before sending a draft or saving an
incoming attachment. Use **Next page** and **Previous page** for long
files. The preview reads the copy held in this mail session. It displays
LF and CRLF as line breaks and leaves the original bytes intact.

For incoming mail, the same text checks also apply to files sent by
the terminal client as `application/octet-stream`. Only an explicit
base64 attachment of that type is eligible. The app never displays
its content as the message body or opens it as a binary file.

Use **Save text attachment** to choose a new empty document. The picker
must grant read and write access so openi2pd can check that the document
is empty. Confirm only if you trust the storage provider. It can read the
file and may synchronize it elsewhere. The client never uses a name
from the message as a path or opens an external viewer. An interrupted write can
leave an empty or partial document. Check it before trying again.

See the [Android router guide](../android.md) and the separate
[Unix terminal client](terminal.md) for other controls and limits.
