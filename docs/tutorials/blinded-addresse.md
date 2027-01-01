<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: blinded addresse.

Documents project documentation.

-->

Encrypted LeaseSet2 Configuration
=================================

[Encrypted LeaseSet](https://i2p.net/en/docs/specs/encryptedleaseset/) is a blinded and encrypted variant of [LeaseSets2 (LS2)](https://i2p.net/en/docs/specs/common-structures/#leaseset2), it hides information from floodfill.

Encrypted LeaseSets are supported only for server tunnels (types: `server`, `http`, `irc`). Client tunnels cannot publish them.

## To enable Encrypted LeaseSet2:

- Signature type must be Red25519 (`signaturetype=11`)
- Set the I2CP parameter `i2cp.leaseSetType=5` in the tunnel section.

Once the tunnel starts, OpenI2Pd automatically generates blinded keys, encrypts the LeaseSet, and publishes it as an Encrypted LeaseSet2.

## Example (No Authentication)

Add this to your `~/.i2pd/tunnels.conf`:

```
[MyEncryptedService]
type = http
host = 127.0.0.1
# local port your web server listens on
port = 8080
# persistent key file (will be created if missing)
keys = encrypted.dat
signaturetype = 11
i2cp.leaseSetType = 5
```

Note: comments in `tunnels.conf` must be on their own line. Anything after `=` is read as part of the value, including a trailing `# comment`.

Save the file and reload the tunnel configuration (`kill -HUP $(cat ~/.i2pd/i2pd.pid)` or `systemctl reload i2pd`) or restart OpenI2Pd.

Note: To access it, you need the b33 address.
Run `keyinfo -b encrypted.dat` to print the blinded b33 address, or inspect the local destinations in the `i2pd-tui` NetDb view.

## Adding Client Authentication

base parameters:

```
# 0 = no auth (default), 1 = DH, 2 = PSK
i2cp.leaseSetAuthType = 0
# (client side only) your private key/base64 PSK
# i2cp.leaseSetPrivKey = <private key or base64 PSK>
```

Option 1: DH Authentication

1. Generate an [X25519](../tools/x25519.md) keypair for each client with the
   bundled `x25519` tool:

```bash
x25519
```

   E.g output:
```
PublicKey:  Ihr8wZS8fuA5Q-Exwb-9tGHpyV6lZfFilYPCx8bNoG0=
PrivateKey: 8HlgzxO-pJ3A1rtcc~7nnz774nyKXLLsVeuDGGlc63o=
```

2. On server side:

```
signaturetype = 11
i2cp.leaseSetType = 5
i2cp.leaseSetAuthType = 1
i2cp.leaseSetClient.dh.1 = friend1:Ihr8wZS8fuA5Q-Exwb-9tGHpyV6lZfFilYPCx8bNoG0=
# Add more clients: i2cp.leaseSetClient.dh.<integer> = name:PublicKey
```

3. On client side:

```
destination = <the b33 address>
i2cp.leaseSetPrivKey = 8HlgzxO-pJ3A1rtcc~7nnz774nyKXLLsVeuDGGlc63o=
```

Option 2: PSK Authentication (uses shared secret key)

1. Generate a random 32-byte PSK in I2P's base64 format. I2P's base64 uses `-` and `~` in place of
   the standard `+` and `/`, so convert the output of `openssl`:

    E.g:
```
$ openssl rand -base64 32 | tr '+/' '-~'
IYM2d-6aqId7k6X~AUMLV5MYNucqS3cCbCxClaO6zM0=
```

2. On server:

```
i2cp.leaseSetAuthType = 2
i2cp.leaseSetClient.psk.1 = friend1:IYM2d-6aqId7k6X~AUMLV5MYNucqS3cCbCxClaO6zM0=
# The same PSK can be used by multiple clients if they share the key.
# To add more clients: i2cp.leaseSetClient.psk.<integer> = name:<base64-encoded-32-byte-PSK>
```

3. On client:

```
destination = <the b33 address>
i2cp.leaseSetPrivKey = IYM2d-6aqId7k6X~AUMLV5MYNucqS3cCbCxClaO6zM0=
```

**Note**: Start with no authentication, verify your b33 works then add auth once basic setup is confirmed.
