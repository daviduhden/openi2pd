<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# IRC client and server tunnels

I2P can carry an IRC connection to a service inside I2P. The server
still sees nicknames, registration fields, channel membership, traffic
patterns and unencrypted messages. Choose identifiers deliberately.

## Connect a client

If you use the [optional Unix IRC client](../user-guide/irc/README.md),
follow its setup guide. To connect a different IRC program over a
plaintext client tunnel, use the same `ircclient` example. Configure
the program to connect to the **local** address and port, such as
`127.0.0.1:16669`. The router resolves the I2P destination internally.

For a program that supports SOCKS, a `socksirc` listener can carry a
connection to a named I2P destination with a nonzero port. Configure
the application to send the destination name to the proxy. Local DNS
resolution could disclose the name. The ordinary SOCKS listener and
a generic `client` tunnel do not apply the [IRC filter](../user-guide/tunnels.md).
Never rely on the filter to remove a real name or a shared secret.

Use a separate nickname, username and real-name field. Turn off direct
file exchange, external URL previews, device information replies and
automatic network fallback in your IRC program. Sending credentials
over IRC exposes them to the receiving service. The filter cannot inspect
IRC commands inside an encrypted stream.

## Publish an IRC service

1. Configure a dedicated listener on your IRC daemon. This example
   uses `127.0.0.1:5555`. Check the daemon's authentication and rate
   limits before forwarding remote clients to it. A loopback source
   address must never grant administrative access or a ban exemption.
2. Add the following server section to the active `tunnels.conf` file.
   Select an unused key filename. Keep this identity separate from your
   IRC client and protect it in backups.

   ```ini
   [chat-server]
   type = irc
   host = 127.0.0.1
   port = 5555
   inport = 6667
   keys = chatserver-key.dat
   ircserver.method = user
   ```

3. [Apply the configuration](../user-guide/services.md#publish-an-existing-tcp-service).
   In **Services**, select the server and press `p` for the public Base32
   destination. Share only this address and I2P port `6667`. Never
   distribute the key file.
4. To withdraw the service, stop it, remove its section and reload.
   Retain the key file to reuse the address later.

### IRC server cloaking and WEBIRC methods

The default `user` method rewrites the hostname in `USER`. The
`webirc` method sends an authenticated `WEBIRC` command to a compatible
daemon before registration. Configure an independent, strong shared
password on both sides. Restrict the backend to the intended tunnel
and avoid broad loopback trust rules. Use the daemon's current
documentation for its authentication syntax.

In the [server settings](../user-guide/tunnels.md#serverirc-tunnels),
`%f` in the hostname template exposes the destination's Base32 hash.
`%c` selects a keyed cloak. A fixed cloak key links a destination across
restarts. An unset key changes with the tunnel lifetime. Neither choice
prevents correlation through nicknames or account use.

A `499` response can indicate a missing backend, malformed registration
or a timeout. Check the local listener, whether the server expects
`WEBIRC` and whether the client completed registration within 30 seconds.
Use an account with limited access to inspect logs. Do not copy cloak
keys, passwords or participant addresses into reports.
