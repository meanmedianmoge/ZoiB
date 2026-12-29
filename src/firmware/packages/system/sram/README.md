# SRAM

Give module connections and audio buffers more fast memory.

**Experimental, optional, ZoiB 5.41 only.** This package changes the running
firmware's allocator. It reuses two L1 data B ranges, including storage
reserved for factory testing and calibration. An unexpected use of that
memory can cause crashes or corrupt a live patch. Back up your work first.
Remove SRAM and power cycle before any factory test or calibration.

## Try it in RAM

1. Save your work and mute monitoring. Measure the patch on the grid.
2. With Monitor active, run `zoib install extras/sram.zpk`. If using NAM
   or IR Room, install the matching `nam.zpk` and `conv.zpk` from this build.
   Replace old effects while a patch without those effects is loaded.
3. Reload the same saved patch. Only new allocations use the extra heaps.
   Compare steady readings and peaks under the same input and MIDI traffic.
4. Power cycle to remove RAM installs. For persistent use, copy the
   packages into `/ZOIB/` alongside Monitor and reboot. To disable SRAM,
   remove `sram.zpk` with power off and reboot. No firmware flash is needed.

The legacy NAM bank overlaps one heap. SRAM refuses activation if an older
NAM instance owns that bank. When SRAM owns it, the old NAM cannot allocate
its private history. Use the matching NAM package even if you load it later.

The stock allocator tries its existing fast heaps first. Additional heaps
serve misses before SDRAM fallback. Gains depend on the patch and load order.
SRAM does not change the DSP meter or effect algorithms. The read-only
`ZSRAM_STATS` request reports active heaps, usage, largest free blocks and
fallback counts. Its wire layout is in `src/shared/wire/sram.h`.
