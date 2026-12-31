<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

Describes offline RouterInfo inspection, outbound rule generation
and explicit cache export.
-->

# routerinfo

Print addresses from one or more RouterInfo files, optionally generate
outbound firewall rules for the peers those addresses describe, or export an
unsigned cache sample for offline review.

**Review the generated text before using it.** A peer can publish an address
it does not control. Check each destination, port, local process and existing
firewall policy. Keep the output private because it identifies the selected
peers. Never pipe it into a shell or firewall. No inbound listener, router
administration port or public service needs to be opened for this tool.

## Offline bootstrap export

```sh
routerinfo --export-reseed --acknowledge-cache-disclosure DATADIR NEW.zip
```

Sharing a cache sample can link an operator to a set of peers. Run the
command only in a trusted directory and send the output privately. It
creates an **unsigned ZIP** containing individually signed RouterInfos.
It cannot serve as a signed SU3 input to the local reseed action. There
is no automatic import, daemon command or Android export action.

Use an operator-owned data directory containing a verifiable `router.info`
and `netDb/rX/routerInfo-HASH.dat` cache entries. Keep both source and
output directories stable during the operation. The tool scans up to
16,384 directory entries, randomizes candidates and selects 50–100 public
records, each at most one hour old. It requires direct IPv4 publication,
distinct hosts across records and known public endpoints, and excludes
self, introduced, hidden, unreachable and invalid descriptors. It does
not apply Java's geographic filter. No profile or private-key directory
is read. Export rejects documentation addresses.

The output must be a new `.zip` file. Publication uses a private temporary
file and a no-replace hard link. Filesystems without hard links cannot
export. An interrupted operation may leave a private `.reseed-*` staging
file. Only the aggregate count is printed on success. A zero or undersized
sample, an existing output or a write failure yields a nonzero exit.

## Syntax

```sh
routerinfo [-6] [-p] [-y] [-f] routerinfo.dat...
routerinfo [-6] [-y] --firewall=BACKEND [options] routerinfo.dat...
routerinfo --export-reseed --acknowledge-cache-disclosure DATADIR NEW.zip
```

The export form must be the first argument and is described under
[offline bootstrap export](#offline-bootstrap-export).

| Option | Meaning |
|---|---|
| `-6` | include IPv6 addresses |
| `-p` | print ports in the address listing (not used by firewall output) |
| `-y` | include the NTCP2 Yggdrasil mesh slot when present |
| `-f` | legacy iptables OUTPUT fragments for compatibility |
| `--firewall=iptables` | full `iptables`/`ip6tables` commands |
| `--firewall=nftables` | `nft add rule` commands |
| `--firewall=windows` | PowerShell `New-NetFirewallRule` commands |
| `--firewall=pf` | OpenBSD `pf.conf` rules |
| `--nft-family=inet\|ip\|ip6` | nftables family (default `inet`) |
| `--nft-table=NAME` | nftables table (default `filter`) |
| `--nft-chain=NAME` | nftables output chain (default `output`) |
| `-h`, `--help` | usage |

You can supply multiple RouterInfo files. Keep them in a stable directory
and use regular files with one hard link and a size from 1 to 4096 bytes.
The reader rejects symlinks, Windows reparse points, empty files and
files over the size limit. Each descriptor must pass signature verification.

The listing shows each input separately. Firewall mode emits each
distinct endpoint once. Use `-6` to include ordinary IPv6 addresses.
The listing accepts `-y` separately.
Firewall mode requires both `-6` and `-y` to include an NTCP2 mesh peer.
An SSU2 address in the mesh range never produces a rule. The tool never
executes firewall commands or modifies system firewall configuration.

The `--nft-*` options require `--firewall=nftables`. Repeating a backend,
family, table or chain with a different value produces a usage error.
Combining `-f` with an explicit backend also produces a usage error.

## Address listing

```sh
routerinfo -6 -p routerInfo.dat
```

Example IPv4 rows from the listing follow.

```text
Router Hash: <base64>
NTCP2: 192.0.2.10:12345
SSU2: 198.51.100.20:4567
```

The listing shows published NTCP2 slots and the SSU2 slots retained by
the RouterInfo parser. A hidden or unreachable router can still have
concrete addresses in this diagnostic view. An unpublished SSU2 slot
can have an unspecified address and port zero.
For listing and rule generation the tool disables reserved-range filtering
in its own parser so it can inspect the documentation addresses in the signed
test fixture. Firewall generation then applies a separate
[address policy](#validation-and-safety). The daemon's policy is unchanged.

## Legacy iptables output (`-f`)

`-f` keeps historical IPv4 output exactly and identifies IPv6 commands with
the `ip6tables` executable prefix.

```sh
routerinfo -f routerInfo.dat
routerinfo -6 -f routerInfo.dat
```

```text
# <router hash>
 -A OUTPUT -p tcp -d 192.0.2.10 --dport 12345 -j ACCEPT
 -A OUTPUT -p udp -d 198.51.100.20 --dport 4567 -j ACCEPT
```

IPv4 output keeps the historical leading space and rule-fragment shape byte
for byte. IPv6 uses an explicit `ip6tables` prefix so the selected address
family is unambiguous.

```text
# <router hash>
ip6tables -A OUTPUT -p tcp -d 2001:db8::10 --dport 12345 -j ACCEPT
```

A mixed `-6 -f` stream contains IPv4 rule fragments and complete IPv6
commands. Separate the families before reviewing the IPv4 fragments.
The same address policy applies to every backend.

## iptables/ip6tables commands

```sh
routerinfo --firewall=iptables routerInfo.dat
routerinfo -6 --firewall=iptables routerInfo.dat
```

```text
# <router hash>
iptables -A OUTPUT -p tcp -d 192.0.2.10 --dport 12345 -j ACCEPT
ip6tables -A OUTPUT -p udp -d 2001:db8::20 --dport 4567 -j ACCEPT
```

The example shows the `-6` invocation. The tool chooses `iptables`
for IPv4 and `ip6tables` for IPv6. Both commands append to the
[`OUTPUT` chain](https://man7.org/linux/man-pages/man8/iptables.8.html)
of the filter table. Review existing rules and their order. The match
uses the remote endpoint and can apply to other local processes.

## nftables

```sh
routerinfo -6 --firewall=nftables \
  --nft-family=inet --nft-table=filter --nft-chain=output \
  routerInfo.dat
```

```text
# <router hash>
nft add rule inet filter output ip daddr 192.0.2.10 tcp dport 12345 accept comment '"openi2pd NTCP2 abcdef12"'
nft add rule inet filter output ip6 daddr 2001:db8::20 udp dport 4567 accept comment '"openi2pd SSU2 abcdef12"'
```

- `inet` accepts both families and selects `ip daddr`/`ip6 daddr` per endpoint.
- `--nft-family=ip` skips IPv6 endpoints. `ip6` skips IPv4 endpoints and
  requires `-6`. Skipped endpoints never become permissive rules.
- Table and chain names must begin with an ASCII letter. The remaining
  characters can be letters, digits, `_`, `-` or `.`, up to 64 characters
  total. The tool rejects common keywords and verdicts such as `table`,
  `accept`, `tcp` and `udp`. Chain names cannot be `input`, `forward`,
  `prerouting`, `postrouting`, `ingress` or `egress`, in any letter case.
- These are POSIX shell commands. Outer single quotes preserve the literal
  double quotes that [nft](https://netfilter.org/projects/nftables/manpage.html)
  needs around comments with spaces and custom identifiers such as
  `'"i2p-peers"'`. A native nft file uses only the inner double quotes.
- The tool cannot inspect the existing table, hook or jump paths. Confirm
  that only locally generated traffic reaches the selected chain through
  the output hook. A chain named `output` alone provides no such guarantee.
  Applying the same commands again would append duplicate rules.

## Windows Defender Firewall

```sh
routerinfo -6 --firewall=windows routerInfo.dat
```

```text
# <router hash>
New-NetFirewallRule -Name 'openi2pd_NTCP2_v4_abcdef12_192.0.2.10_12345' -DisplayName 'openi2pd NTCP2 v4 abcdef12 192.0.2.10:12345' -Group 'openi2pd' -Direction Outbound -Action Allow -Protocol TCP -RemoteAddress '192.0.2.10' -RemotePort 12345 -ErrorAction Stop
New-NetFirewallRule -Name 'openi2pd_SSU2_v6_abcdef12_2001_db8__20_4567' -DisplayName 'openi2pd SSU2 v6 abcdef12 [2001:db8::20]:4567' -Group 'openi2pd' -Direction Outbound -Action Allow -Protocol UDP -RemoteAddress '2001:db8::20' -RemotePort 4567 -ErrorAction Stop
```

- The [NetSecurity cmdlet](https://learn.microsoft.com/en-us/powershell/module/netsecurity/new-netfirewallrule)
  matches the numeric `-RemoteAddress` and `-RemotePort`. Only the display
  name brackets an IPv6 address to distinguish it from the port.
- `-Name` is deterministic across runs, `-Group openi2pd` supports bulk
  cleanup, and `-ErrorAction Stop` prevents a batch from silently continuing
  after a failure. Names include the transport, address family, router-hash
  prefix, address and port. A `~` in the base64 prefix is preserved.
  `-Name` is a unique key. Inspect existing rules before using a new set.
- On a default Windows profile outbound traffic is already allowed, so these
  rules matter when outbound is blocked. They do not open the router's
  inbound listener. An explicit Block rule takes precedence over an Allow.
- The tool cannot know the installed router path. Without `-Program` or a
  profile restriction, other processes and profiles can use the same
  endpoint. Review the scope and inspect the effect with `-WhatIf`.
- Application requires an elevated PowerShell session with permission to
  modify the local firewall. The tool only prints the commands.

## OpenBSD PF

```sh
routerinfo -6 --firewall=pf routerInfo.dat
```

```pf
# <router hash>
pass out quick inet proto tcp to 192.0.2.10 port 12345 keep state label "openi2pd NTCP2 abcdef12"
pass out quick inet6 proto udp to 2001:db8::20 port 4567 keep state label "openi2pd SSU2 abcdef12"
```

The [PF rules](https://man.openbsd.org/pf.conf.5) carry the public router-hash
prefix in a label. The [64-byte field](https://github.com/openbsd/src/blob/master/sys/net/pfvar.h)
includes the terminating NUL. The prefix and transport name leave room for a
48-byte NTCP2 tag or a 49-byte SSU2 tag. The CLI uses eight characters.

Check rule order and interfaces carefully. A matching `quick` rule terminates
evaluation across anchors and the main ruleset, so a later `block` cannot
override it. The templates omit the source, user and interface restrictions.
On a gateway, forwarded packets can also leave through a matching interface.

You can check a candidate file without loading it.

```sh
pfctl -nf candidate.conf
```

## Validation and safety

- A rule requires a published NTCP2 (TCP) or SSU2 (UDP) peer, a numeric
  address and a port from 1 through 65535. The tool skips hidden routers
  and those declaring themselves unreachable (`U`) even when they supply
  concrete addresses. An introducer-only SSU2 record has no direct
  endpoint. The RouterInfo parser can omit unusable addresses from an
  otherwise valid descriptor.
- Each renderer checks the canonical address, family, transport and port,
  even for a hand-built endpoint. The firewall parser rejects hostnames,
  brackets, whitespace, scope identifiers, network prefixes and control
  characters. It never consults DNS.
- The tool skips unspecified, loopback, multicast and router-reserved
  addresses, including private IPv4, link-local, carrier-grade NAT,
  benchmark and broadcast addresses.
- The tool limits ordinary IPv6 rules to the
  [global unicast block](https://www.iana.org/assignments/ipv6-address-space/)
  `2000::/3`. It also excludes the
  [special-purpose blocks](https://www.iana.org/assignments/iana-ipv6-special-registry/)
  `2001::/23` (IETF protocol assignments), `2002::/16` (6to4) and
  `3fff::/20` (documentation). This conservative filter does not establish
  that any individual address is routable or trustworthy.
- The separate `-6 -y` selection admits NTCP2 mesh peers in `0200::/7`.
  The documentation ranges `192.0.2.0/24`, `198.51.100.0/24`, `203.0.113.0/24`
  and `2001:db8::/32` remain available for examples and synthetic fixtures.
  Offline bootstrap export excludes both mesh and documentation addresses.
- Duplicate `(family, transport, address, port)` tuples are removed across all
  input files.
- At most 4096 distinct rules can be emitted. Duplicates and endpoints
  excluded by policy or family consume no slots. If a valid run selects
  no endpoint, the tool writes a diagnostic to stderr and exits 0.
- A rejected file, malformed endpoint reaching the generator, rendering
  error or exceeded limit leaves stdout empty and exits 1. File diagnostics
  identify the input by position. A write failure can leave partial output.
  Check the exit status and discard the output on failure. Usage errors go
  to stderr and `--help` uses stdout.
- `-p` is a listing-only option and is ignored with any firewall backend.
- nftables comments, PowerShell names and PF labels use a restricted tag
  alphabet of ASCII letters, digits and `+ / = _ - ~ .`. PowerShell strings
  use single quotes and double embedded apostrophes.

## Compatibility

All four backends can be generated on any supported operating system.
Choose the target firewall syntax explicitly. RouterInfo key and address
formats are unchanged.

## Tests

`tests/test-routerinfo-firewall.cpp` compares synthetic IPv4 and IPv6 text
for both transports and all four targets. It covers the legacy prefix,
nftables shell quoting and family selection, PowerShell display names,
PF label limits, mesh opt-in, special-purpose prefixes, port boundaries
and direct renderer rejection of invalid endpoints. It also checks how
duplicate, excluded and new endpoints behave at the 4096-rule limit.

`tools-smoke` uses the production serializer to sign synthetic descriptors.
It compares the address listing and firewall selection for published,
hidden, unreachable, private, unpublished and mesh peers. It covers every
backend, legacy `-f`, custom nftables names, family selection and duplicate
endpoints. It checks the diagnostic and empty stdout for rejected options,
malformed second inputs, damaged signatures, missing, empty and oversized
files, directories and, on Unix, symbolic and hard links. See the
[testing guide](../testing.md).

Text comparisons do not verify native syntax. Use an isolated test host
with synthetic addresses for each target. For nftables, a native candidate
needs a suitable table and chain. Write each rule as a top-level `add rule`
statement without the executable name or outer shell quotes. For example,
the IPv4 command above gives this statement.

```text
add rule inet filter output ip daddr 192.0.2.10 tcp dport 12345 accept comment "openi2pd NTCP2 abcdef12"
```

```sh
# iptables/ip6tables: wrap the command output in a temporary restore file
# containing *filter, :OUTPUT ACCEPT [0:0], the -A OUTPUT rules and COMMIT.
iptables-restore --test candidate.rules
ip6tables-restore --test candidate6.rules

# Check the native statements with the matching table and output chain.
nft -c -f candidate.nft

# OpenBSD PF (syntax only; does not load the ruleset).
pfctl -nf candidate.conf

# Windows Defender Firewall: validate from an elevated PowerShell session
# with -WhatIf on each generated New-NetFirewallRule command.
```

The PowerShell check requires a Windows host. The generator and its
offline text tests never invoke these firewall utilities.
