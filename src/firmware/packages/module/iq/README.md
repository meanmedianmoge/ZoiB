# I/Q

Split a mono signal into two outputs about 90 degrees apart.

Use the pair for frequency shifting or waveshaping. Both paths use
all-pass filters, so use I as the phase reference for Q. Mixing Q
with the dry input will give a different phase relationship.

For a frequency shifter, multiply I and Q by separate sine waves of
the same frequency, with the second sine lagging the first by a quarter
cycle. Subtract the products for the upper sideband or add them for
the lower sideband.

This fork assigns I/Q function ID 17 (patch type 273). Function ID 15
belongs to Slope Filter. Use this fork's iq.zpk when sharing patches.
