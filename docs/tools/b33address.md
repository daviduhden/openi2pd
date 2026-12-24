<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: b33address.

Documents project documentation.

-->

# b33address

Derive a b33 (blinded) address from a destination.

## Syntax

```sh
b33address [--secret-file <file>]
```

Reads one base64 destination (public key) from stdin and prints the b33 address
and today's blinded store hash. `--secret-file` reads a bounded file containing
the base64-encoded `i2cp.leaseSetSecret` value and derives the secret-bound
b33 address for a secret-blinded destination; without it the unsecreted
address is derived.

## Example

```sh
keyinfo -d service.keys | b33address
keyinfo -d service.keys | b33address --secret-file leaseSetSecret.txt
```

## Output

`<b33>.b32.i2p` and the current store hash in base64. The address rotates by
day and requires an Ed25519 or RedDSA destination.

## Security

The input is a public destination, not a private key. `--secret-file` reads
secret material from a file, never logs it, wipes the decoded bytes, and keeps
the file out of process arguments. The tool hashes/blinds locally and performs
no network access.

## Compatibility

Uses `BlindedPublicKey` from `libi2pd`, matching the EncryptedLeaseSet/b33
scheme used by current I2P implementations.
