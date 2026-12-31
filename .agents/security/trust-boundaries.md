<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent trust boundaries.
-->

# Trust boundaries

- **External network/I2P peers**: untrusted bytes and identities; parse
  with bounded readers, validate signatures/AEAD and never grant file,
  process or admin authority.
- **Persisted data**: treat RouterInfo, LeaseSets, profiles, torrents,
  address-book feeds, configuration and private inputs as untrusted until
  validated. Storage workers are confined to one delegated root and never
  receive general paths or network sockets.
- **Core**: holds legacy network + persistent-write + key authority; a
  core compromise remains high impact and must not be described as
  isolated. Worker crashes or policy failures never downgrade to an
  unrestricted process.
- **Worker IPC**: typed, versioned and bounded; peer credentials/pipe
  identity (including Windows low-integrity/container/capability checks and
  OpenBSD imsg endpoint adoption/envelope checks), operation role,
  descriptor policy, generation fencing and explicit cancellation/timeouts
  are part of the boundary. Test-only same-process Windows accept seams are
  not production boundaries.
- **Local administration and applications**: loopback/local socket with
  same-user peer checks or protected pipe DACL; fixed typed admin commands
  only; no generic shell/path/config writer, browser console or implicit
  elevated retry. Optional applications use separate homes/routes and I2P
  destinations only.
- **Host OS/platform**: App Sandbox/SAF/Keystore, pledge/unveil,
  seccomp/Landlock/Capsicum, Windows tokens/AppContainer/Job Objects and
  service-manager policies are enforcement boundaries only after native
  validation; missing mandatory enforcement fails closed.

Cross-cutting rule: no boundary may silently combine external network
access with general persistent writes. The core's current legacy combination
is explicitly listed as residual risk until migration completes.
