<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent concurrency contracts.
-->

# Concurrency and asynchronous lifecycle

Canonical references:
[`docs/security/memory-safety-2026.md`](../../docs/security/memory-safety-2026.md)
and `openi2pd-memory-security` skill.

- Every executor has one documented owner and teardown order. Do not hold
  a mutex across network or blocking persistence; never invoke foreign
  callbacks under a lock.
- Asynchronous callbacks use weak ownership or generation/epoch fencing and
  are canceled or discarded on stop, replacement, expiry and teardown.
  Timers, resolvers, socket reads, queued tasks and pending provider output
  must be retired before owner destruction.
- Queue admission checks share a lock or atomic state with enqueue and
  shutdown; local backpressure never penalizes a remote peer.
- A worker restart gets a new generation; stale replies and ambiguous writes
  are never replayed. Stop drains only admitted work and never self-joins
  from a handler thread.
- Lifecycle changes require a cancellation/stale-completion regression and
  a TSan/manual campaign entry; do not claim thread safety from source
  inspection alone.
