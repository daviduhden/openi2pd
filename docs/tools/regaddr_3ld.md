<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: regaddr 3ld.

Documents project documentation.

-->

# regaddr_3ld

Create a three-level subdomain registration record in three steps.

## Syntax

```sh
regaddr_3ld step1 <subdomain-keys> <subdomain> > step1.txt
regaddr_3ld step2 step1.txt <domain-keys> <domain> > step2.txt
regaddr_3ld step3 step2.txt <subdomain-keys> > step3.txt
```

## Example

```sh
regaddr_3ld step1 sub.keys sub.example.i2p > step1.txt
regaddr_3ld step2 step1.txt example.keys example.i2p > step2.txt
regaddr_3ld step3 step2.txt sub.keys > step3.txt
```

## Errors and streams

The tool has no help option, so the step grammar is a usage error: it goes to
stderr with status 1, and stdout stays empty. A rejected name or an unreadable
step file/key file also reports the reason on stderr with status 2. Only the
signed record is written to stdout.

## Steps

`step1` reads the subdomain key file and writes the initial unsigned
`name=destination#!action=addsubdomain` record.
`step2` reads that record and the old domain key file, adds the current
date, old destination and old name, and appends the old destination
signature.
`step3` reads the step2 record and the subdomain key file and appends the
final signature.

## Security

Step2 and step3 sign with the corresponding private keys; step1 only needs the
subdomain public destination and writes no signature. Keep step files and keys
private until the final record is submitted.

## Compatibility

Produces the `addsubdomain` record format with `olddest`, `oldname`, `oldsig`,
and final `sig` fields. The final record can be checked with `verifyhost`.
