# Head

Play one to eight delay taps from a named Buffer.

Match the ID of a [Buffer](buffer.md) in the patch. In delay mode, **time**
sets the first tap as a fraction of the buffer length, with a minimum of
one audio block. In sync mode the first delay is **div** notes divided by
**mul**, using the named Transport's tempo even when stopped. A missing
or conflicting source, or a synced delay longer than the buffer, gives silence.

With multiple heads, **spread** sets how much of the remaining buffer to
use between the first and last taps. **Gain shape** sets the relative
levels of the taps. The output is a normalized wet mix. Mix the dry signal
separately. Requires ZBase with audio history.
