<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Ownership and shutdown

Trace the lifetime of the buffer, callback target and executor separately.
A shared owner keeps storage alive. A generation check prevents a stale
completion from acting on a replacement. Shutdown also needs to prevent
new work from being admitted while handlers drain.

For a new queue, document which thread consumes it, how capacity is
charged, and how failed scheduling releases the reservation. Remove
registry entries by their exact owner and release callbacks outside locks.
Test cancellation before execution, replacement under the same key,
and destruction when the executor never runs again.

See [architecture](../architecture.md) and [testing](../testing.md).
