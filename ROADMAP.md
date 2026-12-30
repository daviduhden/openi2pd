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

Verify the destination pre-start listener lifecycle, the direct-garlic
netDb sender binding and go-away replies, and the PGP/MIME shared tree
budget in authorized mixed and optional application runs.

Exercise Windows service stop, desktop input and installer upgrades
in all four languages. Compare the Linux executable policy before
and after installation. Check individual provider availability and
concurrent transport sessions with each supported crypto library.

Compare first startup with reviewed tunnel reloads at the file, byte
and section limits. Verify behavior during an interrupted update and
after a worker rejects an input. Check that firewall output follows the
signed router's publication policy on each supported platform.

Exercise blinded destination renewal across UTC midnight and longer
device suspension. Check that the signed record and any required secret
and client grant still agree before accepting new routes. Preserve the
configured tag window when starting a DHT or tracker listener.

Compare Streaming acknowledgment and retransmission behavior when the
first data packet is delayed. Exercise multiple clients sharing a lookup
as one disconnects. Check recovery after a profile or address book read
fails, including changes to file permissions while the router is running.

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

Qualify the experimental FreeBSD, NetBSD and macOS builds individually.
Exercise the service identities, local terminal authentication and
orderly shutdown before deciding which ports can ship. Check kernel
capability limits and denied operations separately on FreeBSD.

Compare the optional [mail](docs/user-guide/mail/terminal.md) and
[IRC](docs/user-guide/irc/README.md) clients with independent peers.
Priorities include safe recovery of saved drafts, a separate delivery
check before resubmission, independent
[PGP/MIME](docs/user-guide/mail/openpgp.md) clients, private conversation
identity changes and [mobile session recovery](docs/user-guide/irc/android.md).
Check Android client availability and private view lifetime independently
from the router. Keep
optional encryption providers independent of the router.

Exercise metadata and file exchange with Java I2PSnark across restarts.
Improve package upgrade coverage, service supervision and reproducible
artifacts. Follow the [platform matrix](docs/packaging/COMPATIBILITY.md)
for the status of each target.
