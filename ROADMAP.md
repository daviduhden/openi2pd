<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Roadmap

The [changelog](CHANGELOG.md) covers delivered changes. These priorities
describe planned work without promising a release date.

## Route selection and mixed clients

Check fail-closed routing across restarts and session reuse. Compare SAM
negotiation on both bridges. Extend the isolated network to cover referral
paths and I2PSnark transfers in both directions. Track [remaining cases](docs/parity/remaining-work.md).

## Reliability and upgrades

Compare daemon and embedded ownership during contested startup, explicit
configuration rejection, shutdown and retry. Exercise both relay families
through a full SSU2 session and confirm that a stale datagram cannot
reach the next association after control-channel loss.

Exercise SSU2 timer retirement across restarts and Android recovery after
interrupted asset installation. Track Go extraction, native adapter
linkage and Windows manual assembly independently in the
[regression inventory](docs/BUILD-REGRESSIONS.md).

Verify recovery from interrupted storage writes and worker exits. Exercise
long-running routers, preserve existing identities and paused downloads
during upgrades, and expand Android storage-provider coverage.
Exercise cancellation under sustained provider stalls and repeat ARM64
startup checks across CPU generations.
Extend the Linux daemon upgrade check to cover package-managed state,
address-book changes and partial torrent downloads.

## I2P compatibility

Compare published I2P Java releases with the native router in both
directions. Priorities include transport negotiation, tunnel renewal,
encrypted destination lookups, client delivery and private test networks.
See [known differences](docs/interoperability/known-differences.md).

## Administration and isolation

Extend typed local controls, improve accessibility and keep the terminal
and Android interfaces consistent. Reduce the router's direct network
and filesystem authority as platform isolation becomes available.

## Applications and distribution

Exercise metadata and file exchange with Java I2PSnark across restarts.
Improve package upgrade coverage, service supervision and reproducible
artifacts. Follow the [platform matrix](docs/packaging/COMPATIBILITY.md)
for the status of each target.
