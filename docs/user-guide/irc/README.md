<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Chat over I2P in a terminal

`i2pd-irc` is a separate, optional terminal program available on Unix and,
in the source tree, as a native Win32 console client (see the
[Windows IRC guide](windows.md)). You need a UTF-8 terminal, an I2P router, an IRC service on I2P and
an account name of your choice. The server sees your nickname and can
record activity. Use a pseudonym you do not use elsewhere. People in
a channel can read what you send there.

On a phone or tablet, use the [Android instructions](android.md).
The command list, private messaging choices and session lifetime differ.

## Prepare a route

Find the service's **I2P destination and port** from a trusted source.
The example uses a fictitious address. Replace `chat.example.i2p` and
the service port in both places. Pick an unused local port above 1023.

1. Add a dedicated section to the router's [tunnel file](../tunnels.md).
   The distributed `IRC-ILITA` example is a generic tunnel. Leave that
   section alone or disable it if you do not need it.

   ```ini
   [private-chat]
   type = ircclient
   address = 127.0.0.1
   port = 16669
   destination = chat.example.i2p
   destinationport = 6667
   ```

2. Reload the tunnel configuration or [restart the router](../run.md).
   Check the listener and service in the router's **Services** view.
   A listener on another address or a TLS listener will fail the check.
3. Start the optional client as the user running the personal router.

   ```sh
   i2pd-irc --network garden chat.example.i2p 16669 6667 Finch
   ```

   `garden` is a local label. `Finch` is the nickname sent to IRC. The
   first port is local, the second is the I2P service port. Port `0`
   selects that exact I2P port. Use `--socket /absolute/path` on POSIX or a
   drive-qualified local path on Windows (see the [Windows IRC
   guide](windows.md)) if the local console endpoint is elsewhere. The
   program opens offline.
4. Type `/connect` and press Enter. Wait for the online state. Use
   `/list` or join a known channel with `/join #garden`. Wait for the
   server to confirm the join. Check the network and channel in the
   title before you type a message.
5. Use `/part` to leave the current channel, `/disconnect` to disconnect
   this network or `/quit` to close the program. To remove the listener,
   remove only its section and reload. Keep any identity files private.

The client checks the listener before and after each connection. A new
listener or a different mapping stops the attempt. A route check cannot
identify the person running the remote service. Check your address book.

For an independently managed I2P tunnel, including one provided by I2P
Java, `--trust-external-tunnel` deliberately skips the native check for
**all** networks in the process. Verify ownership and mappings before
use. An unrelated local listener could receive your IRC traffic in this
mode. Never use this switch to recover from a failed native check.

## Work with several networks

Repeat `--network NAME DESTINATION LOCAL_PORT I2P_PORT NICK` for up to
eight networks. Use different labels, listener ports and profile paths.
Options following a network belong to that network.

| Option | Effect |
|---|---|
| `--alt-nick Finch2` | Nickname to request once if the server reports the primary nickname in use during registration. |
| `--join '#garden'` | Join after registration. Repeat for each desired channel. Quote the channel name in the shell. |
| `--connect` | Start this connection on launch. |
| `--reconnect` | Retry a lost connection with increasing delays. Check the route after repeated failures. |
| `--otr-profile DIRECTORY` | Open a previously created private profile for this network. |

`--lang en`, `--lang es`, `--lang ru` and `--lang zh-Hans` select the
interface language. Use `--keymap default`, `--keymap vi` or
`--keymap emacs` to select the line editor; page scrolling also follows
the profile, while security confirmation remains **F8**. Command names stay
the same.
Labels and nicknames in the launch command can appear in process lists
and shell history. Keep credentials out of arguments and messages.

| Key | Action |
|---|---|
| F1 | Read command help. Esc returns to chat. |
| F2, F6 | Cycle networks or view the directory. Use `/network garden` to select a label. |
| F3, F7 | Cycle conversations or jump to unread activity on this network. |
| F4, F5 | Read the participant list or security details. |
| F9 | Toggle the side panels when space permits. |
| Page Up, Page Down | Scroll the current view. |
| Tab | Complete a unique command, channel or participant. |
| F8, Esc | Confirm a pending security decision or cancel it. |

If the target, connection or protection state changes during editing,
cancel the field and start again. Use a terminal with [bracketed
paste](../tui/terminal-compatibility.md). Without delimiters a paste can
look like typed commands. Do not paste credentials or multiple lines.

## Choose a conversation

- `/switch #garden` selects a joined channel. `/names` requests its
  participants and `/topic` reads the topic. `/topic :New topic`
  requests a change. The server controls permissions.
- `/query Robin` selects a private peer. `/msg Robin text` names the
  recipient explicitly. `/close` leaves the channel or closes a query.
  Read the protection state before sending a private message.
- `/me waves` is an action. `/notice #garden text` sends a notice.
  Protected private conversations reject both forms.
- `/who #garden`, `/whois Robin` and `/whowas Robin` request user
  information. `/nick Finch2` changes your nickname. Changing identities
  can interrupt a protected conversation.
- `/away` and `/back` set and clear your away state. `/ignore Robin`
  and `/unignore Robin` change the local ignore list.
- `/invite Robin #garden`, `/kick Robin`, `/mode`, `/op Robin`,
  `/deop Robin`, `/voice Robin`, `/devoice Robin`, `/ban Robin` and
  `/unban Robin` use the selected room unless a channel is specified.
  Ban commands use a nickname mask. Arbitrary host masks and channel
  passwords are unavailable.
- `/search text` filters recent local messages. `/search` cancels the
  filter. `/clear` clears local event history for the selected network.
  This cannot erase another person's copy or a terminal transcript.

F4 shows the participant list. Symbols such as `@` and `+` describe
channel roles assigned by the server. With IRCv3 `multi-prefix`, a
participant can have several symbols in the list. If the server changes
the role symbols or enables or withdraws this feature, the client clears
the old symbols. Wait for the current list to finish, then use `/names`
to refresh it. A channel role cannot verify a private contact.

## Protect private messages

The default policy requires Off-the-Record Messaging (OTR). An
installation without OTR can still join ordinary channels. It cannot
send protected messages. Channels **never** receive OTR protection.

With the system provider installed, create an identity in an existing
private parent directory. Choose an unused final directory name.
Replace the example account details first.

```sh
i2pd-irc --network garden chat.example.i2p 16669 6667 Finch \
  --otr-profile "$HOME/private/garden" --create-identity garden
```

On Windows use a drive-qualified local path with the protected
owner-restricted ACL described in the [Windows IRC guide](windows.md) and
[OTR guide](otr.md). Read the prompt and press F8 only if the account is
correct. Creation runs offline. To use the identity, repeat the command
without `--create-identity garden`. Keep the directory out of shared
storage. **The files contain unencrypted key material.** Restrict access to
the directory and backups. Never send these files in a bug report.

1. Connect and open `/query Robin`. Ask your contact to open a private
   conversation with you. Start negotiation with `/otr start`.
2. Use F5 or `/otr fingerprint`. Compare both public fingerprints in
   full over an independently authenticated channel.
3. Type `/otr verify` followed by a space and the complete peer
   fingerprint as displayed. Review the identity and press F8. Your
   contact must check your fingerprint independently.
4. After verifying the current fingerprint, use `/otr untrust` to revoke
   that decision or `/otr stop` to end the session. Investigate changed
   identities before sending again.
5. With an encrypted conversation open, you can instead compare a shared
   secret: type `/otr smp`, enter the agreed secret at the hidden prompt
   and press Enter. Never put the secret on the normal command line. F5
   shows SMP state and `/otr smp-abort` stops an attempt. A successful
   shared-secret comparison verifies the active fingerprint; answering a
   peer's question instead proves your identity to that peer without
   verifying the peer. A mismatch or timeout leaves existing trust
   unchanged and never sends plaintext.

Use `/otr policy` to inspect the network policy. A change such as
`/otr policy verified` requires confirmation. It affects all private
conversations on that network.

| Policy | Consequence |
|---|---|
| `block` | Reject private chat. |
| `required` | Require encryption. An encrypted, unverified peer is allowed. |
| `verified` | Require encryption and a verified peer fingerprint. |
| `opportunistic` | Attempt negotiation when possible. Send again only after checking the resulting state. |
| `manual`, `plain` | Permit unencrypted private messages for eligible peers. Manual mode requires you to start negotiation. |

A refused message is never retried automatically as plaintext. A
previously protected peer can remain locked even after policy changes.
Read the [profile and trust limits](../../architecture/otr.md) before
moving an identity. IRC servers can observe timing, routing and account
metadata. Decrypted text remains visible locally and to the recipient.

## When something goes wrong

| Symptom | What to check |
|---|---|
| Route refused | Check the router account, socket, local port, `ircclient` type, exact I2P destination and service port. Reload if necessary and use `/reconnect`. |
| No reply or disconnected | Check that the router has tunnels, the service is reachable over I2P and the nickname is available. The filter also limits line size and rate. |
| Private send refused | Select the correct peer. Check F5, the policy, the profile and both clients' [OTR compatibility](../../compatibility/irc.md). Do not assume a refused message was delivered. |
| Profile cannot open | Check ownership, permissions, the configured account and whether another instance holds the profile. Preserve existing files for recovery. |
| Incomplete participant list | Wait for the previous reply to end before repeating `/names`. If it never ends, reconnect. A room with more than 512 participants exceeds the local limit. |

For a third-party client or an inbound server see
[IRC tunnels](../../tutorials/irc.md).
