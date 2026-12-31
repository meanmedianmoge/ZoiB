# Transport

Time transport master

The transport module is the big boss of time in your patches, it serves the
same role as the transport in most DAW software: it knows the beats per
minute, the meter, etc. Use one or more Sync LFO modules to distribute the
clock throughout your patch.

The transport module can handle your MIDI sync in both master and slave mode.
It supports SPP mode (song position pointer) so you always know where your "one"
is. No more tears getting all your gear in sync.

Sync LFO and Sync Gate follow the named Transport without cables. Leave
**outputs** off for the original three inputs. Turn it on to add four CV
outputs for patching other modules. They follow the same clock snapshot
as Sync LFO and Sync Gate. Start, stop and reset pulses last one audio
block. A reset can coincide with a start or occur while stopped.

If two masters share a name, the outputs go low. Once the conflict clears,
the running level returns without a false start or stop pulse.
