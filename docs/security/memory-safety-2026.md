<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: memory safety and concurrency.

Documents ownership, lifetime, shutdown and validation guidance for
C++23 code.

-->

# Memory safety and concurrency

The public audit overview is in the
[security audit](../security/README.md). This page summarizes the
ownership, lifetime and concurrency contracts that reviewers check.
Detailed audit findings and validation records are maintained with the
repository outside the installed documentation tree.

## Ownership and shutdown

Trace the lifetime of a buffer, callback target and executor separately.
A shared owner keeps storage alive. A generation check prevents a stale
completion from acting on a replacement. Shutdown also needs to prevent
new work from being admitted while handlers drain.

For a new queue, document which thread consumes it, how capacity is
charged, and how failed scheduling releases the reservation. Remove
registry entries by their exact owner and release callbacks outside
locks. Test cancellation before execution, replacement under the same
key, and destruction when the executor never runs again.

## Review rules

- Prefer owned values (`std::string`, `std::vector`, `std::array`,
  `std::span`) and explicit ownership (`unique_ptr`, `shared_ptr`,
  `weak_ptr`) over borrowed views that can outlive storage.
- Centralize untrusted binary decoding in checked readers/writers with
  remaining-length arithmetic, complete-field consumption and explicit
  bounds. Preserve I2P wire and persisted formats.
- Check size, sign, alignment, endian and descriptor lifetimes on every
  platform. Do not assume pointer, `long`, `off_t` or `size_t` width.
- Use the project's cleanse helpers or maintained OS/library primitives
  for secrets. Do not rely on `memset` or plain assignment that an
  optimizing compiler may elide.
- Avoid new unbounded allocations proportional to peer-controlled
  lengths. Enforce per-component and global budgets with backpressure.
- Preserve exception safety and rollback on failed initialization,
  persistence or worker publication. A failed security policy
  installation fails closed.
- Treat cancellation, timeout and partial I/O as explicit states. A
  missing acknowledgement does not establish that a write failed, and an
  ambiguous write must not be replayed automatically.

## Validation limits

Dynamic ASan, UBSan, TSan and LSan runs and platform sandbox behavior
require the manual validation lanes on the target toolchains and hosts.
A static review does not substitute for a sanitizer, fuzzer or live
platform run; see [architecture](../architecture.md),
[testing](../testing.md) and the
[platform guides](platforms/linux.md).
