<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# macOS experimental LaunchDaemon template

macOS is an experimental, source-only development platform. It is not a
release platform, has no binary or bottle, and the template in this
directory is not installed by CMake. No native build, signing or runtime
validation has been performed. The authoritative human guide remains
[`docs/packaging/MACOS.md`](../../docs/packaging/MACOS.md).

## Files

- `dev.uhden.i2pd.plist` is a disabled system LaunchDaemon template for
  a dedicated non-login `i2pd` account and group. It sets a private umask,
  disables core dumps, leaves automatic restart off and starts the checked
  service helper. The exact dictionary is pinned by the shared static
  service check, so proposed hardening keys (`ProcessType=Background`,
  `Nice`, `LowPriorityIO`, `AbandonProcessGroup=false`,
  `ThrottleInterval`, explicit `/dev/null` standard paths and file/process
  resource limits) require a coordinated check and documentation update
  rather than a local-only template edit. The template is not a sandbox:
  launchd still starts the helper as the configured identity with that
  identity's filesystem and network access.
- No App Sandbox entitlement file, Keychain key-storage adapter or XPC
  service is provided. App Sandbox enforcement requires a signed,
  validated entitlement set with reviewed absolute-path and network
  exceptions; shipping an unvalidated template would either be ignored or
  grant broader exceptions than the router needs. XPC is not implemented
  and no private sandbox or service APIs are used. Router key storage
  remains file-based under the private service directory; do not describe
  it as Keychain-backed.

## Operational boundary

The router rejects requested isolated worker profiles on macOS; there is
no enabled worker sandbox or XPC separation. Local terminal administration
still uses the Unix stream socket and peer-identity check described in the
macOS guide. The service helper checks the `i2pd` identity, root-owned
configuration, file modes and private state directory before replacing
itself with the foreground router. Keep the helper, executable,
configuration, certificates and their parent paths under administrator
control, and keep `/private/var/db/i2pd` owned by `i2pd:i2pd` mode 0700.

## Manual validation pending

Before any macOS support claim, verify on arm64 and x86_64: `plutil -lint`
for the property list, the effective launchd disabled state, account and
path refusals, fragment-size/count limits, core-dump and descriptor
limits, private log output, shutdown timing, upgrade/uninstall and worker
profile refusal. A future App Sandbox or XPC design needs its own signed
build and explicit exception review; this template does not claim either.
