# Package metrics

The CLI and `zoib_metrics()` use the same MIDI services on 2.5.1 through 2.6.2.
Keep each pedal's loader and packages together. Reading metrics requires
no package upgrades. ZPK v4 adds POWF and SRAM counter descriptors, while
the SDK continues to read the existing statistics services and NAM/IR CV
outputs. No patch rewiring is required.

    zoib metrics
    zoib metrics powf
    zoib metrics sram.largest
    zoib metrics .state
    zoib metrics conv.peak

The optional filter matches any part of `PACKAGE.name` regardless of case.
Unmatched filters, absent services and absent modules produce no rows.
Use `zoib status` to check which packages are active. PLAN has an internal
step counter that the CLI and SDK metrics service do not expose.

Each line gives a metric and its value. Module rows also identify the
zero-based graph node and the module's first grid position. For example,
`CONV.peak 5 2:7 45678` means IR Room at graph index 5 on page 2, cell 7
has used up to 45,678 cycles for one render. Indices may change after edits.

| Metric | Meaning |
| --- | --- |
| `POWF.blocks` | Audio blocks since installation |
| `POWF.hits`, `POWF.misses` | Cached results and recomputations for calls with a cache slot |
| `POWF.overflow`, `POWF.bypass` | Calls beyond the cache capacity and calls excluded by their arguments |
| `SRAM.applied` | Bit mask for heaps 0 and 1 (1 and 2), allocation hook (64) and jack optimization (128) |
| `SRAM.spilled` | Eligible requests the extra heaps could not serve |
| `SRAM.index0`, `SRAM.index1` | Heap index, or −1 if absent |
| `SRAM.usableN`, `SRAM.liveN`, `SRAM.largestN` | Usable bytes, allocated bytes and largest free block for range N (0 or 1) |
| `SRAM.servedN` | Allocations served by range N |
| `NAM.state`, `CONV.state` | 0 loading, 1 preparing (IR Room), 2 ready, negative SDK error code on failure |
| `CONV.peak` | Highest IR render cost in cycles. A reading of 524288 means at least that many cycles. |

For the POWF hit rate over an interval, divide the change in hits by the
change in hits plus the change in misses. Skip intervals with no eligible
calls. Counters are unsigned 32-bit values and can wrap or reset on reboot.

## SDK

Call `zoib_metrics(session, filter, visitor, context)` with a null or empty
filter for all readings. Copy each `struct zoib_metric` to keep it.
Use `value.text` for display or `raw` for calculations. Interpret state and
heap index as signed 32-bit integers. A nonzero visitor result stops the
scan and is returned to the caller. Applications loading an older ABI 5
library dynamically should check for the new symbol before enabling metrics.

POWF and SRAM each need one MIDI round trip. NAM and IR Room use PATCHMID
to read the graph and sample matching CV outputs with a revision guard.
These reads are sequential. Discard partial results on errors and fetch
again after edits finish. Prefer a filtered request for frequent sampling.
