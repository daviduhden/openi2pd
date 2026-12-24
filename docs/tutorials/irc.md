<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: irc.

Documents project documentation.

-->

Anonymous chat servers
======================

## Connect to anonymous IRC server

You can connect to IRC servers in I2P by using **Socks proxy**. By default, it listens at ``127.0.0.1:4447`` 
(look at [configuration docs](../user-guide/configuration.md) for details).
Configure your IRC client to use this Socks proxy and connect to I2P servers just like to any other servers.

*Alternatively*, you may want to create **client I2P tunnel** to specific server.
This way, i2pd will "bind" IRC server port on your computer and you will be able to connect to server without modifying any IRC client settings.

To connect to IRC server at *irc.ilita.i2p:6667*, add this to ~/.i2pd/tunnels.conf:

    [IRC2]
    type = client
    address = 127.0.0.1
    port = 6669 
    destination = irc.ilita.i2p
    destinationport = 6667
    #keys = irc-client-key.dat

Reload the tunnel configuration (`kill -HUP $(cat ~/.i2pd/i2pd.pid)` or `systemctl reload i2pd`) or restart i2pd, then connect to irc://127.0.0.1:6669 with your IRC client.

### Recommended for better anonymity:
Disable all `CTCP` replies/responses and `DCC` (send/receive) in your IRC client settings.

## Running anonymous IRC server

1) Run your IRC server software and find out which host:port it uses (for example, 127.0.0.1:5555).

   For small private IRC servers you can use [miniircd](https://github.com/jrosdahl/miniircd), for large public networks [UnreadIRCd](https://www.unrealircd.org/).

2) Configure i2pd to create IRC server tunnel.

   Simplest case, if your server does not support WebIRC, add this to ~/.i2pd/tunnels.conf:

```
[anon-chatserver]
type = irc
host = 127.0.0.1     
port = 5555
keys = chatserver-key.dat
```

   And that is it.

   Alternatively, if your IRC server supports WebIRC, for example, UnreadIRCd, put this into UnrealIRCd config:

```
webirc {
    mask 127.*.*.*;
    password your_password;
};
```

   Also change line:

    modes-on-connect "+ixw";

   to

    modes-on-connect "+iw";

   And this in ~/.i2pd/tunnels.conf:

    [anon-chatserver]
    type = irc
    host = 127.0.0.1
    port = 5555
    keys = chatserver-key.dat
    webircpassword = your_password


### IRC server cloaking and WEBIRC methods

The `irc` tunnel supports the Java-compatible registration methods and
cloaking options. Set them in the tunnel section:

```ini
[anon-chatserver]
type = irc
host = 127.0.0.1
port = 5555
keys = chatserver-key.dat
ircserver.method = webirc
ircserver.cloakKey = change-me-keep-private
ircserver.fakeHostname = %f.b32.i2p
ircserver.webircSpoofIP = 127.0.0.1
ircserver.webircPassword = your_password
```

| Option | Meaning |
|---|---|
| `ircserver.method` | `user` (default; rewrite the `USER` hostname) or `webirc` (send one `WEBIRC` command before registration). |
| `ircserver.cloakKey` | Optional passphrase; trimmed and SHA-256 hashed into a stable cloak. Unset or empty generates a random key for the tunnel lifetime. Never logged. |
| `ircserver.fakeHostname` | Cloak display template; `%f` expands to the destination b32 hash and `%c` to the keyed cloak. |
| `ircserver.webircSpoofIP` | IP address placed in the `WEBIRC` command. |
| `ircserver.webircPassword` | Secret password for `webirc`. Required when `method=webirc`; never logged. |
| `webircpassword` | Legacy WEBIRC password. A nonempty value selects `webirc` unless `ircserver.method` is set explicitly. |

The server waits for complete CRLF registration lines with bounded line count
and a 30-second timeout, and sends an IRC 499 error before closing malformed
or timed-out registrations. The client tunnel filter accepts IRCv3 tags,
`PASS`/`AUTHENTICATE`/`CAP`, preserves `USER` fields and rewrites `PING`/`PONG`
statefully; CTCP `DCC`/`XDCC` remains blocked by default.

3) Securing UnrealIRCd

   By default if you run an openi2pd service, I2P will connect to the IRCd at localhost using IP 127.0.0.1
   
   This is bad for two reasons:
   
   First, you would be unable to separate I2P traffic from other localhost traffic.
   Second, all I2P users would be unbanable because 127.0.0.1 is exempt from all bans, including glines.

   So, we can fake host to separate localhost traffic from i2pd traffic.

   To do this, we will create the directory that UnrealIRCd will access and create the socket file:

```
    mkdir /etc/i2pd/unrealircd
    chown unrealircd:unrealircd /etc/i2pd/unrealircd
    chmod 750 /etc/i2pd/unrealircd
```
   NOTE: This assumes your IRCd user is called unrealircd. If not, change the unrealircd:unrealircd in the chown command of above.

   If you are on Debian/Ubuntu and have AppArmor installed (you probably do!) then run the next few commands. If you don't do this then everything will fail mysteriously later.

   Still as root, run:
```
    echo "/etc/i2pd/unrealircd/i2pd_ircd.socket rw," >>/etc/apparmor.d/local/usr.bin.i2pd
    apparmor_parser -r /etc/apparmor.d/usr.bin.i2pd
```

   Configure UnrealIRCd, adding this to your unrealircd.conf file:
```
    listen {
    file "/etc/i2pd/unrealircd/i2pd_ircd.socket";
    mode 0777;
    spoof-ip 127.0.0.3;
    }
```

   And to turn off ban checking:
```
   except ban {
    mask { ip 127.0.0.3; }
    type { blacklist; connect-flood; maxperip; handshake-data-flood; }
    }
```
   
   We will create a communication that act like bridge between a TCP/IP on port 5555 and UNIX socket located at "/etc/i2pd/unrealircd/i2pd_ircd.socket".

   Just run:
```
    socat TCP-LISTEN:5555,bind=localhost,reuseaddr,fork UNIX-CONNECT:/etc/i2pd/unrealircd/i2pd_ircd.socket &
```
   This way, when users connecting on I2P tunnel client address, they will be redirect to 127.0.0.1:5555 that will bridge to Unix Socket created by UnrealIrcd, that come up with an IP 127.0.0.3 and exempt them from ban checking.

4) Restart i2pd.

5) Find b32 destination of your anonymous IRC server.

   Use `keyinfo -d anon-chatserver.dat` or the `i2pd-tui` NetDb view to get the address. It looks like \<long random string\>.b32.i2p.

   Clients will use this address to connect to your server anonymously.
