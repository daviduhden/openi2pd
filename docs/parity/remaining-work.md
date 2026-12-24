<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity remaining work.
-->

# Remaining work

This list is a prioritized index; the full state is in
`data/proposals.tsv`. Work is not limited to previously registered
items: subagent audits may add new proposals, especially around
applications and administrative operations.

## P0 blockers

- Keep manual CI green on the published tree: fix static-contract,
  build, test and packaging failures before closing parity rows.
- Live bidirectional hybrid/PQ transcript evidence (PROP-302).
- Signing failure propagation and identity/key validation across
  consumers (PROP-301 and related).

## P1 core protocol and services

- NTCP2 admission/options/socket ownership (PROP-002, PROP-003,
  NET-172).
- SSU2 socket sharing and relay/PeerTest coverage; memory-pool lifetime is
  closed statically by AUDIT-DEC24-03 (shared-state deleters).
- netDb floodfill/go-away/pdrop and stale RouterInfo/LeaseSet gaps
  (PROP-009..012, PROP-408, PROP-1203/1204).
- Tunnel pool diversity/cross-destination coordination and build
  behavior (PROP-006..008, PROP-407).
- I2CP/SAM authentication, deferred delivery, multiplexing and TLS
  (PROP-101..105).
- Streaming overload/limits and datagram options/capacity
  (PROP-106..108, PROP-118/119).
- Address-book signed updates and multi-destination names
  (PROP-110/111).
- Crypto RSA signing/key generation, hybrid transcripts and secret
  blinding (PROP-2003/2004, PROP-302).
- Privilege-separation completion for network/router/verifier and
  remaining persistence authority (PROP-503..510 and related).

## P2 applications and administration

- I2PSnark layered bandwidth/queue/upload slots, endgame/sequential,
  metadata and web-seed/import features (PROP-202..214, 2008/2009/2015).
- I2PTunnel modes/IRC/Streamr and proxy parity (PROP-113..117).
- Native administrative parity for Java console operations, TUI/Android
  diagnostics and configuration (PROP-401..416, 2014/2016).
- SusiMail-equivalent native mail capabilities if retained by stable
  Java distribution (PROP-2010).
- Address-book blockfile compatibility and update/plugin policy
  (PROP-2011/2012).
- Reverse blind-data cache and client destination negative cache
  (PROP-2005, PROP-2007); MetaLeaseSet parsing/serving and I2CP status
  reporting exist and `I2P-016` client resolution is dropped as not a
  Java 2.14.1 gap.
- Current residual batch: I2PControl hashed password persistence
  (`PROP-2018`), address-book TLS/redirect implementation (`PROP-2040`),
  HTTP server-tunnel pipelining second-request policy, Streaming
  per-destination access/`limitAction` options, torrent tracker deadlines,
  UDP transaction retransmission/backoff and BEP 9 peer ceiling, Android UI
  torrent creation V1/cancel commands, and global/device/enforcing/package
  runtime evidence.

## P3/P4 user experience, platforms and distribution

- TUI advanced graphs/filters/accessibility and Android/Localization
  completion.
- macOS portability audit and Homebrew bottles; Guix/Nix/NixOS/Gentoo
  packaging tracks (maintained in their packaging program).
- Performance benchmarks and long-running recovery evidence.

## Execution rule

Work continues while technically justified improvements remain. Do not
stop after an inventory or first commit; use subagent audits to discover
new actionable gaps and drive each through implementation, review,
commit, push and manual CI validation.
