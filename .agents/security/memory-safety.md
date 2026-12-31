<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent memory safety notes.
-->

# Memory safety and C++23

Canonical references:
[`docs/security/memory-safety-2026.md`](../../docs/security/memory-safety-2026.md)
and the `openi2pd-cpp23` / `openi2pd-memory-security` skills.

## Review rules

- Prefer owned values (`std::string`, `std::vector`, `std::array`,
  `std::span`) and explicit ownership (`unique_ptr`, `shared_ptr`,
  `weak_ptr`) over borrowed views that can outlive storage.
- Centralize untrusted binary decoding in checked readers/writers with
  remaining-length arithmetic, complete-field consumption and explicit
  bounds; preserve I2P wire and persisted formats.
- Check size, sign, alignment, endian and descriptor lifetimes on every
  platform; do not assume pointer, `long`, `off_t` or `size_t` width.
- Use the project's cleanse helpers or maintained OS/library primitives for
  secrets; do not rely on `memset`/plain assignment that an optimizing
  compiler may elide.
- Avoid new unbounded allocations proportional to peer-controlled lengths;
  enforce per-component and global budgets with backpressure.
- Preserve exception safety and rollback on failed initialization,
  persistence or worker publication. A failed security policy installation
  fails closed.

## Residual areas

Dynamic ASan/UBSan/TSan/LSan and platform execution remain pending for the
current tree. Static review findings are tracked in
[`.agents/audits/build-regressions/BUILD-REGRESSIONS.md`](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) and the
pending validation register.
