<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent security index.
-->

# Agent security register

This directory is the operational security index for agents. Human
documentation remains under [`docs/security/`](../../docs/security/README.md).
The records here describe the checked-in source tree only; no entry is
runtime validation unless it names an exact published revision and an
authorized manual run.

## Read first

- [Architecture and trust boundaries](architecture.md)
- [Trust boundaries](trust-boundaries.md)
- [Process and capability matrix](process-matrix.md)
- [IPC and operation contracts](ipc-contracts.md)
- [Memory safety and C++23](memory-safety.md)
- [Concurrency contracts](concurrency.md)
- [Privacy and logging](privacy.md)
- [Platform capabilities](platform-capabilities.md)
- [Dependencies and supply chain](dependencies.md)
- [Impact matrix](impact-matrix.md)
- [Review checklist](review-checklist.md)
- [Pending validations](pending-validations.md)
- [Continuation](continuation.md)

## Invariants

1. A process with external network authority must not also hold general
   persistent-write authority. The router core still records its legacy
   combined authority explicitly and must not be described as compliant.
2. Every local IPC operation is typed, versioned, length-bounded and
   checked against the shared role/operation registry plus the platform
   peer identity. Descriptors are declared per message type and closed on
   every rejection path.
3. Secrets are not persisted in ordinary diagnostics, listed in generic
   enumerations or sent to resolvers or clearnet fallbacks by services
   that are expected to operate exclusively over I2P.
4. Worker sandbox installation fails closed. A missing platform
   mechanism must not silently turn into an unrestricted process.
5. Any security change updates the relevant human guide, this register,
   the tracking registers, prepared regressions and pending validation
   entries. See [AGENTS.md](../../AGENTS.md).
