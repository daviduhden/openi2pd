<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Design decisions

Each proposal shares its numeric suffix with its [feature](inventory.md)
and [validation](validation.md).

* **PROP-0424**. Preserve component count in numeric SAM comparisons.
  Use the Java 3.0 upper-bound exception only in candidate selection.
* **PROP-0425**. Copy permission to send directly alongside the referral
  hash. A connected first peer says nothing about the path to the next peer.
* **PROP-0426**. Send a standard BTIH magnet after the user confirms
  the legacy I2PSnark topic. The optional digest grants no authority.
* **PROP-0427**. Build a contiguous heap for eligible new pieces. Keep
  alternatives available if the first piece cannot acquire a block.
* **PROP-0428**. Resolve explicit trust against the current certificate scan before starting network services.
* **PROP-0429**. Admit a destination only after parsing its peer restrictions as a unit. Keep them stable through renewal.

See [implementation](implementation.md) for the corresponding code paths
and [exceptions](exceptions.md) for deliberate differences.
