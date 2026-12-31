<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: b33offlinekeys.

Documents project documentation.

-->

# b33offlinekeys

Create per-day offline keys that let a router publish an encrypted (b33)
LeaseSet without holding the destination signing key.

## Syntax

```sh
b33offlinekeys [--secret-file <file>] <output-keys-file> <destination-keys-file> [<days>]
```

The destination must be Ed25519 or RedDSA. `<output-keys-file>` is the file
handed to the router; it must differ from the destination key file. Days
default to 365 and are bounded by `kMaxDays` (1..65535). The address and day
count of a created batch are printed on stdout; every rejection (unusable
argument, offline-key input, non-blindable destination, generation or write
failure) is reported on stderr with its documented non-zero status, so a
failed run leaves stdout empty. For a secret-blinded destination,
`--secret-file` reads the base64-encoded `i2cp.leaseSetSecret` value from a
bounded file so the printed address and offline batch match the router; an
invalid secret exits 10 without output, and the secret is never printed or
logged.

## Example

```sh
b33offlinekeys b33batch.dat service.keys 30
b33offlinekeys --secret-file leaseSetSecret.txt b33batch.dat service.keys 30
```

Tunnel configuration:

```ini
[my-service]
type = server
keys = b33batch.dat
i2cp.leaseSetType = 5
# Secret-blinded destinations also set the same leaseSetSecret value.
# i2cp.leaseSetSecret = <base64 value from your private configuration>
```

## Security

Reads the destination private key and writes a new private key batch. The
output is created with owner-only permissions on POSIX (best-effort owner
read/write on Windows). Keep both offline. The batch expires; publication
stops when the days run out.

## Compatibility

The format is read by i2pd 2.62+ and follows the encrypted LeaseSet offline
signature scheme.
The command uses the destination keys and the requested day count to build the
online offline-signature block and the per-day b33 batch; it refuses an input
that already contains an offline signature.
