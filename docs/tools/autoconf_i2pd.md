<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: autoconf i2pd.

Documents project documentation.

-->

# autoconf_i2pd

Interactive generator for an `i2pd.conf` configuration file.

## Syntax

```sh
autoconf_i2pd
```

Follow the prompts for language (`ru`, `en`, `es`, `zh-Hans` or `zh`),
connectivity mode and configuration paths and options. The clearnet mode asks
for individual router, NTCP2 and SSU2 settings. The Yggdrasil-only mode writes
a predefined `meshnets.yggdrasil` profile with IPv4, IPv6 and the ordinary
transports disabled, plus `daemon = true` on non-Windows systems.
The generated file is printed and saved under a chosen name. The default
filename is `i2pd_.conf` when the save prompt is answered with an empty line.
The tool installs the file through an atomic writer, so an existing target is
replaced as a whole or left unchanged on failure. It is a convenience tool; it
does not start or modify a running router.

Single-token answers accept up to 4096 bytes. For optional text fields,
an oversized token produces a diagnostic and omits the setting. The rest
of the line is discarded before the next prompt. Review the printed
configuration before saving.

## Security

Do not run it as root. Review the generated file before installing it, and do
not include secrets in shared output. The tool only writes the file you name.

## Compatibility

The generated file targets the current option set. The old web-console options
are not generated; local administration uses `[tui]`.
