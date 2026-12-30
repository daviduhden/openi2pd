<!--
See the LICENSE file at the top of the project tree for copyright and
license details.
-->

# Chat over I2P on Android

In a development build with the optional IRC client, start the router,
wait for it to connect and open **More → IRC over I2P**. Opening this
screen leaves IRC disconnected. You can use one server at a time.

**The IRC server can read and record messages.** I2P carries your traffic
to the service. Everyone in a channel can read what you send there.
Direct messages are blocked by default. Android has no Off-the-Record
Messaging (OTR) support. Use a new nickname and keep passwords, channel
keys and identifying information out of messages and commands.

## Set up the tunnel

1. Get the I2P destination and service port from a trusted source.
   [Check the local address book](../android/router.md#check-an-address-or-mail-tunnel)
   before using a name. Enter a lowercase I2P name or complete
   Base32 address. The placeholder `chat.example.i2p` is fictitious.
2. Choose a free **Local port** from 1024 to 65535. The suggested port
   is 16669. Enter the service port in **I2P port**. The suggestion
   of 6667 must match the service. Use 0 only for an existing tunnel
   that specifies that exact destination port.
3. Select **Review tunnel**. Check both ports and the destination.
   If you need a new listener, choose **Save tunnel**. The router
   stores a profile named after the local port, such as `ADIrc16669`.
   It uses a temporary identity and starts when loaded. Other apps
   on the device may be able to reach the local port.
4. Review and apply the [tunnel reload](../android/router.md#manage-tunnels)
   or restart the router. Check the result before repeating any queued
   or unconfirmed change. Return to **IRC over I2P** and enter the same
   destination and ports.

The client needs a dedicated `ircclient` tunnel on `127.0.0.1` without
TLS on the listener. A generic client tunnel cannot pass the check.
The client asks the router to verify this route before and after the
local connection. An absent, changed or mismatched listener stops the
attempt. A matching tunnel cannot verify the server operator or the
person behind a nickname.

## Connect and choose a conversation

1. Enter a **Nickname** of up to 32 ASCII characters. Start with a
   letter and avoid names reserved for IRC services. To join a channel
   after registration, enter its name, for example `#garden`. Otherwise
   leave **Channel** empty.
2. To exchange unencrypted direct messages, select **Allow unencrypted
   direct messages for this connection**. This choice expires after
   one attempt. To change it, disconnect and start a new connection.
3. Select **Connect to IRC**. Wait for **Connected** and for the server
   to confirm the channel. If the nickname is taken, enter `/nick Finch2`
   under **IRC commands** and select **Run command**. Replace the
   example with a nickname of your choice.
4. Enter a channel beginning with `#` or `&` and choose **Join channel**.
   If you enabled direct messages, enter a channel or nickname and
   choose **Open conversation**. Choose a conversation from the list
   to switch back to it. Check the destination on the send button.

On a narrow screen, **Conversations and controls** opens the list,
commands, topic and participants. **Show chat** returns to the recent
messages. When both panes fit, you can use them side by side. Scroll
to reach controls when the keyboard is open or the text size is large.

## Send and read messages

- Write a single line in **Message**. The 510-byte IRC limit includes
  the command and destination. Some characters use several UTF-8 bytes.
  Shorten a refused line before trying again.
- Select a participant to add a nickname to the draft. Mentions use a
  text label and a different background. If the participant list is
  incomplete or the server changes role symbols such as `@` and `+`,
  wait for the current list to finish and choose **Refresh participants**.
  If the server never finishes the reply, reconnect. A large channel
  can exceed the local limit of 512 participants.
- Use **Search recent messages** to filter by sender or text on the
  device. The view shows up to 32 recent events, including server
  replies. A reply can concern another channel. Check its target.
  **Close search** restores the recent list.
- Read the result after sending. **Queued locally** or a local copy
  of a message leaves delivery unconfirmed. If the connection drops,
  check with the recipient before repeating the message.
- A partial server update or a pending protocol reply can cause the
  client to refuse a request. The client discards the refused request.
  Wait for the update, check the selected conversation and enter the
  message again if you still want to send it.

Use the separate command field for slash commands. The message field
rejects lines that begin with a slash. Choose **Show examples** for
help. The server decides which channel operations you may perform.

| Task | Example |
|---|---|
| List channels and join one | `/list`, then `/join #garden` |
| Request participants or the topic | `/names` or `/topic` |
| Describe an action | `/me waves` |
| Start a direct chat with permission enabled | `/query Robin` |
| Mute or unmute a nickname | `/ignore Robin` or `/unignore Robin` |
| Leave a channel or close a direct chat | `/close` |
| Clear local events for this connection | `/clear` |

## End a session

Changing the selected conversation or nickname clears the previous
draft. Resizing the same view keeps it. **Disconnect**, leaving the
screen or Android stopping or recreating the screen closes the session
and clears the local chat. This can happen during rotation. Reconnecting
requires a new action. Other participants and the server can keep copies.
The screen requests capture protection. Your keyboard and accessibility
services can still receive text.

Closing IRC leaves saved tunnels in place. To remove an exact managed
profile, enter the same destination and ports, select **Review tunnel**
and confirm **Remove tunnel**. Apply the reload or restart the router.
Manage custom profiles in **Runtime administration**. See the separate
[Unix terminal client](README.md) for multi-network sessions and OTR.
