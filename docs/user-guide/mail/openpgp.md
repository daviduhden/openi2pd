<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Protect a message with OpenPGP

This option is in the development version of the
[mail client](terminal.md) or the [Windows mail client](windows.md).
Check `i2pd-mail --help` for `--openpgp`. Builds without the option can
still send ordinary mail. The Android reader has no OpenPGP provider.
The Windows provider is statically reviewed and currently runs GPGME inside
the mail process; manual Windows validation and a separate helper process
remain pending.

Use encryption for the text and attachments. Use a signature to let
the reader check who controlled a particular signing key. Neither
operation authenticates the displayed From address or conceals the
subject, date or recipients from the mail service. Leave sensitive
details out of the subject. I2P carries the connection to the service.
The service can still see the account, login, timing and message size.

## Set up separate mail keys

Use a maintained local GnuPG installation and an ordinary user account.
Prepare a dedicated private directory with one existing GnuPG home per
mailbox. For `Alice@mail.i2p` the final directory must be named `Alice`,
including case. Use the same user to own both directories. On POSIX set mode
`0700` and avoid symbolic links. On Windows use a drive-qualified local
NTFS path whose owner is the current user, with a protected DACL limited to
that user and SYSTEM (an existing protected directory may also include
built-in Administrators), persistent ACLs and no reparse points or hard
links. Keep the optional attachment exchange
directory outside this tree. Use an absolute path for each directory.

```sh
# POSIX
i2pd-mail --openpgp "$HOME/private/mail-keys" --attachments "$HOME/private/mail-files"
# Windows PowerShell (drive-qualified local paths)
i2pd-mail.exe --openpgp 'C:\private\mail-keys' --attachments 'C:\private\mail-files'
```

The mail client does not create identity keys or change owner trust.
Use your regular key management tools with the dedicated home to
provision the signing key and establish trust in recipient addresses.
Do not place router keys or chat keys there. A home with local engine
configuration overrides can be rejected. Check
[provider requirements](../../architecture/mail.md#optional-openpgp-provider)
before using an existing home. Back up your private keys separately.
Forgetting a mailbox in the terminal leaves its keyring intact.

## Check a fingerprint

1. Select the local account and press **p**. The first list shows
   keys for that address in its own keyring.
2. Press **/** to enter a recipient's local account name. Clear the
   field to see all public keys. Press **Enter** to read the entire
   fingerprint, including on narrow terminals.
3. Compare it with the key owner's fingerprint through an independent,
   authenticated channel. Check the recipient and spelling as well.
4. To export a public certificate, select it and press **e**. Choose
   a new filename in the attachment directory. The exported data may
   reveal other identities on the same key.
5. Where **i** is available, import a single ASCII-armored public key
   from the attachment directory. Use a private, regular file of at
   most 128 KiB. Check the displayed fingerprint before confirming.
   A successful import does not assign trust.

An address must match a usable, trusted identity on the selected key.
A known fingerprint alone does not establish that relationship. Recheck
expired or revoked keys with their owners. Changes to a remote key
are not fetched automatically.

## Send and read

Each new draft starts in **Plain mail**. Press **p** in that draft,
select a mode and confirm the change. Review the mode again before
submitting, particularly for a reply or forward.

| Mode | What the recipient can do |
|---|---|
| Plain mail | Read the content without a key. |
| Sign mail | Read the text and check a detached signature. |
| Encrypt mail | Decrypt with a recipient key. The message has no signature. |
| Sign and encrypt | Decrypt and check the signature inside the protected content. |

Press **s**. Choose a signing key if requested and a trusted encryption
key for each recipient, including Bcc. Review the full addresses,
fingerprints, files and message. A failed operation stops submission.
The client never retries a protected draft as plain mail. Encrypted
submissions leave no readable copy in Sent. You need a recipient key
to open the encrypted message yourself.
Any [saved plain draft](terminal.md#draft-file-format) remains readable
on disk even if you encrypt the message later.

When reading, an OpenPGP preview is unverified. Press **p** to open a
supported PGP/MIME envelope. The separate view shows the protected
content and signature status. Check the fingerprint even for a trusted
key. Copying an attachment with **x** creates a readable file. Closing
the view does not erase exported files or terminal scrollback.

## If an operation fails

Check the home, permissions, mailbox spelling, key capabilities, local
trust and revocation status. The provider cannot open a passphrase
dialog. A locked secret key must already be available through your
local key agent. Keep passphrases out of shell arguments and the mail
password field.

An oversized message, unsupported envelope, changed content, ambiguous
signature or unavailable key can also prevent opening. A canceled import
may have changed the local keyring. Inspect it before repeating the
operation. If the POSIX helper exited, restart the program after dealing
with any in-memory drafts. The Windows binding runs GPGME in the mail
process, so a provider failure ends that process rather than a separate
helper; restart it after inspecting the keyring. Check
[uncertain delivery](terminal.md) separately before resubmitting mail.
