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
* **PROP-0435**. Expose the native router through checked C and Go entry points with explicit configuration and unwind partial startup on every error.
* **PROP-0436**. Acquire directory exclusion before cleanup and retain the same ownership through persistence and drain.
* **PROP-0437**. Bind each SOCKS relay to its accepted local endpoint, suppress direct transport publication and retire stale controls after disconnect. Track destination start separately from listener existence so listeners registered before Start still start the LeaseSet service once.
* **PROP-0438**. Carry the requested referral permission through deferred drains and select the recipient's garlic envelope for tunneled netDb replies. A clove of a directly received garlic inherits the authenticated outer peer while tunnel garlic supplies no route authority; a non-floodfill returns its RouterInfo as a go-away on applicable acknowledgements and search replies unless hidden or storing its own key.

See [implementation](implementation.md) for the corresponding code paths
and [exceptions](exceptions.md) for deliberate differences.
