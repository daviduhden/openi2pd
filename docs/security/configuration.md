<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: security configuration.

Documents security configuration guidance.

-->

# Security configuration

Keep configuration files and the data directory private to the service
account; never expose administrative listeners to external interfaces.
Administrative I2PControl and local TUI transports are loopback/local-only
and authenticated or peer-scoped by default. Run the router as an
unprivileged account and keep its configuration files owned by that
account or root with no group/world write access.

## Privilege separation

On Unix, `privsep.enabled` and the per-role options
(`privsep.log` defaulting to true when `privsep.enabled=true`,
`privsep.artifacts`, `privsep.routerstorage`, `privsep.torrentroots` with
tunnel `isolatedstorage`, `privsep.network`, `privsep.ntcp2`,
`privsep.routersigner`, `privsep.reseedverifier`) are opt-in;
`privsep.user`/`privsep.group` select a non-root worker account.
Check the platform guide and [process capabilities](process-capabilities.md)
for supported roles: an unavailable sandbox refuses the role instead of
falling back to an unrestricted process. A root daemon with isolation
enabled must configure a non-root worker identity, and the delegated
storage root must be owned by it. Start the daemon from an absolute
executable path because worker launch freezes the executable location and
does not resolve it through `$PATH`.

The core still retains general network access and filesystem writes.
Enabling a worker does not reduce the privileges of a process running in
the same account or UID, and does not protect against a compromised core.

## Listeners, services and secrets

Bind proxies, SAM/I2CP and torrent RPC to loopback or explicitly intended
interfaces, use authentication where supported, and disable unused
services. Do not enable automatic outproxies, clearnet fallbacks,
tracking or external assets. Local application listeners such as the
optional mail/IRC service endpoints grant access to configured tunnels or
credentials; restrict them to the intended user and destination.

Treat `i2pcontrol.passwd`, router and transport keys, destination keys,
service TLS material, optional client credentials, Sybil analysis output
and backups as secrets. Keep backups offline and private, preserve
ownership and modes on restore, retain the zero-length `i2pd.lock` with
the data directory and avoid copying keys or passwords into shell
arguments, logs, repositories or diagnostics.

## Logging and diagnostics

Choose `log = file` with a private `logfile` or `log = syslog`; avoid
debug levels in long-running deployments and review diagnostics before
sharing. Prefer an owner-only directory and file for file logging. A
failed private-file setup stops startup instead of falling back to
standard output. See [logs and privacy](privacy.md).

## Updates and verification

Verify updates from the project release page: check the signed immutable
tag, the `SHA256SUMS` and `SHA512SUMS` manifests and each asset's
`.BUILDINFO`, and verify the Android signing certificate separately.
Do not install artifacts validated only by a local or unreviewed build.
Back up keys and private state offline before upgrading and keep
software versions matched across the daemon, workers, TUI and tools.
See [download verification](../releases/4.2.0.md#downloads-and-verification)
and [reproducible builds](../maintainers/reproducible-builds.md).
