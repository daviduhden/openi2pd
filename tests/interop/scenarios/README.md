<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Isolated I2PSnark comparison plans

[snark.tsv](snark.tsv) contains test specifications. All rows are
`NOT_EXECUTED` and `AWAITING_SUPERVISOR_APPROVAL`. The [Linux Snark
driver](../README.md#isolated-i2psnark-file-exchange) prepares the following
checks in each ordered pair. Keep the [fixture results](../FIXTURES.md#12-isolated-i2psnark-file-exchange)
separate from the verdict on a full row.

| Cases | Driver coverage and limits |
|---|---|
| TEST-4701, TEST-4702 | Exercise both creators, exchange the resulting metainfo and transfer files from the only seed. Check both directions and both controls. |
| TEST-4703, TEST-4704 | Transfer the S fixture from the only seed in both directions and with both controls. |
| TEST-4706 | Resolve only the M fixture's hex BTIH magnet and check the recovered info bytes. Base32 magnets, legacy `maggot://` topics and S magnets are separate open rows TEST-4724, TEST-4725 and TEST-4726. |
| TEST-4707 | Request M metadata from the sole peer and check the recovered info bytes before payload admission. Pre-payload event timing remains open. |
| TEST-4708 | Observe tracker referral on S and rediscovery on M. A separate S reconnect remains open. |
| TEST-4711 | Transfer private S and M with the primary tracker. Public-discovery observers and negotiated extension traces remain open. |
| TEST-4713 | Verify the two shared boundaries with M's creator-recorded piece size: 128 KiB for Java-created `bundle`, and 256 KiB for native-created `bundle` and the M metadata fixture. |
| TEST-4717 | Invalidate one piece on a stopped receiver and reacquire it from the same seed. A partial-session restart after file loss still needs its own trial. |
| TEST-4723 | Build each Linux role pair with OpenSSL 3.x and 4.x. Mixed providers, LibreSSL and capability traces remain open. |

TEST-4705, TEST-4709–4710, TEST-4712, TEST-4714–4716 and TEST-4718–4722
still need separate arrangements for multiple peers, discovery, scheduling,
in-flight pause, bad peer data, social extensions and Android storage.
TEST-4724 (Base32 magnet), TEST-4725 (legacy `maggot://` topic) and
TEST-4726 (S magnet) explicitly cover the magnet forms and fixture left out
of TEST-4706; none is implemented by the current driver.
The driver checks the two senders at its tracker. During the magnet
trial the peers may negotiate PEX because the torrent omits the private
flag. No intermediary supplies peers. The driver cannot observe every
attempted connection or attribute every block in a multi-peer swarm.

## Instances and fixtures

The TSV has one header, tab-separated UTF-8 fields and one row per case.
J means Java I2PSnark from `i2p-2.14.1` at
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. N means native openi2pd.
A means N on Android with a real test document provider. The arrow points
from source to sink for the operation under study. For each J>N or N>J
case, obtain J>J and N>N controls with the same inputs and then swap the
mixed roles as a separate observation. BOTH requires all four combinations.
Keep each heterogeneous group and its two homogeneous controls distinct.
For Android use desktop controls for peer behavior and N>A or A>N as the
device control. Never attribute SAF behavior to the desktop controls.

Use independent fresh identities, directories, ports and peer caches per
instance. Deny external egress, Internet DNS, public reseeding, open trackers
and web seeds. Supply only controlled I2P destinations and local router
bootstrap material. Default to one private-lab I2P HTTP tracker and no
DHT or PEX. Enable only the additional discovery paths specified per row.
Observe attempted as well as completed connections. Any external attempt
fails the case. Tear down processes, isolated storage and grants after
collecting redacted evidence, even on timeout.

* S is a synthetic file of 8 MiB plus 37 bytes. Concatenate consecutive
  unsigned 64-bit big-endian integers beginning at zero and truncate to
  this length. Each full block then identifies its own position.
* M splits S in order into `a.bin` (1 MiB plus 7 bytes), `nested/b.bin`
  (4 MiB) and `nested/c.bin` (remainder). For selection cases use a fixed
  v1 metainfo fixture with 256 KiB pieces. For creation cases record the
  creator's actual piece size and ordered file list. Never compare the hashes
  of two independently created dictionaries as a substitute for import.

## Evidence and verdict

For each trial retain the case and role IDs, both full revisions, platform,
architecture, compiler, crypto provider and version, topology, sanitized
configuration, monotonic duration, cause, result and evidence references.
Record a per-stage deadline before starting. Separate router reachability,
discovery, metadata, block transfer, storage and control failures. Retain
synthetic file sizes and digests, piece verification counts, peer-attributed
byte counters, event order and row-specific evidence. Exclude keys, real
URIs, private destination records and raw process dumps.

Every positive transfer needs a fresh receiver, nonzero peer-attributed
payload, completed piece checks and exact selected file bytes against the
fixture. Require a verified read after reopening files. In social cases also
transfer S between the peers exchanging the extension. For negative phases
require an observed triggering event and a positive control before accepting
absence of a forbidden action. Normalize ephemeral IDs, timestamps and
ordering of independent events only. Preserve wire fields, data and outcomes.

Use PASS only for a complete trial satisfying every assertion. Record FAIL
for discrepancies, TIMEOUT for expired deadlines, BLOCKED for missing
prerequisites, UNSUPPORTED for unavailable capabilities, INFRASTRUCTURE_ERROR
for broken isolation or tooling and SKIP for explicitly omitted trials.
None of these latter states establishes compatibility. See the [peer
limits](../../../docs/interoperability/torrents.md) and [SAF recovery
contract](../../../docs/torrent/saf-storage.md).

For TEST-4725 paste a synthetic legacy `maggot://` topic with and
without a 40-hex suffix. Use a separate controlled DHT with no tracker.
Cancel the native preview first and require zero discovery attempts.
Repeat with confirmation and compare the resulting BTIH and payload.
Reject a malformed suffix on native and record Java's more permissive
parsing separately. For TEST-4711 distinguish an extension advertisement
from actual topic disclosure. Java can advertise comments or DHT globally.
