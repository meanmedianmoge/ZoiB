# Sync LFO

Transport-synced modulation and trigger pulses.

This is a LFO (low frequency oscillator) that slaves to the transport: it runs
when the transport runs and stops when the transport stops, it always is synced
to the Transport's time and phase. Set both modules to the same transport
(A by default); no timing cable is needed.

The options allow you to set a division and multiplication factor for the LFO
with respect to the transport time beat, so for example you can make the LFO
make 7 cycles for every 3 transport cycles for your grooviest polyrythm
cravings.

Set the output wave shape to 'trigger' for a single-block trigger pulse to
drive and sync other modules like your loopers, samplers, sequencers, etc.

Enable **phase input** to shift the waveform and trigger timing. The center
is neutral. At 62.5% the LFO is a quarter cycle ahead. Moving the control
alone does not fire a trigger.

Enable **swing control** to bend the waveform within each cycle. Above center
the wave advances faster at first, then slows down. Below center it does the
reverse. Swing leaves trigger timing unchanged. Both inputs default to off.
