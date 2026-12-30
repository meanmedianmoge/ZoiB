# Sync Gate

Start and stop a gate in sync with the Transport time

This module turns a sloppy button press into a gate that starts and stops
exactly on the beat, synced to the master transport time.

The `quantize` option sets when the gate is allowed to start: on the next
bar, or on the next note of the chosen length. Choose `immediate` to start
right away, without waiting for the next tick.

The `duration note` and `duration count` options together set how long the
gate stays high: count times note, so 4 and `bar` give four bars. Start and
length are independent: you can start on the next quarter note and still get
four full bars.

Set `duration count` to `unlimited` for a gate without a fixed length: the
gate then follows the level on `request` for as long as you hold it, but it
rises and falls only on the `quantize` grid. The `duration note` option has
no effect in this mode.

For a timed gate, a CV edge arriving one audio block after a grid crossing
still counts for that beat. This lets a square or trigger from Sync LFO
drive a gate on every beat. The gate opens when the edge arrives and ends
on the original grid. Later requests wait for the next crossing. Requests
during an active timed gate do not retrigger it.
