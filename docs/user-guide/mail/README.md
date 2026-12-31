<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Mail over I2P

`i2pd-mail` is an optional native terminal client for mail services on I2P.
It uses checked local I2P client tunnels and never opens a direct Internet
connection. The Android application provides a separate optional Views
client. Neither client claims end-to-end TLS.

| Task | Guide |
|---|---|
| Configure and use the terminal client | [Terminal mail](terminal.md) |
| Use optional OpenPGP/PGP-MIME | [OpenPGP](openpgp.md) |
| Build and use the Windows console client | [Windows mail](windows.md) |
| Use the Android mail screen | [Android mail](android.md) |
| Review the protocol and isolation contract | [Mail architecture](../../architecture/mail.md) |
| Compare behavior with SusiMail | [Mail compatibility](../../compatibility/mail.md) |

The native terminal client supports POP3 retrieval, SMTP submission with
AUTH LOGIN or PLAIN, safe MIME/HTML text projection, attachments, local
drafts and contacts, and read-only IMAP access when explicitly
configured. IMAP uses INBOX by default and can inspect one custom
mailbox with `--imap-folder NAME`. It keeps messages on the server and
never issues POP3 DELE or IMAP folder/flag writes. Passwords are
requested per transaction and are not persisted.

Mail and IRC are optional components: `I2PD_BUILD_MAIL=ON` and
`I2PD_WITH_OPENPGP=ON` control the desktop build. A router-only build keeps
the router independent of mail dependencies and starts no mail accounts,
tunnels, files or keys.
