# POWF

Cache repeated power calculations to reduce audio processing time.

**Experimental, optional, firmware 5.41 only.** POWF hooks the stock
`powf()` function and audio block callback. Save edits and mute monitoring
before testing. An incompatible hook can interrupt audio or crash the device.

## Try it in RAM

With Monitor active, run `zoib install extras/powf.zpk`. POWF takes effect
on the running patch. Compare the grid meter and peaks over several cycles
of any modulation. Power cycle to remove a RAM install. To keep POWF across
boots, copy `powf.zpk` to `/ZOIB/` with the power off and reboot. Remove the
file and reboot to disable it. It can run alone or alongside [SRAM](sram.md).

Each audio block starts at the first of 64 cache slots. A result is reused
only when both argument bit patterns match the pair stored at that position.
A miss calls the original function and stores its result. Calls beyond the
table, nonpositive bases, zero exponents, nonfinite inputs and calls outside
the audio interrupt use the original function. A patch with changing CVs
may get few hits and pay extra overhead.

The read-only `ZPOWF_STATS` request returns cumulative block, hit, miss,
overflow and bypass counts. See `src/shared/wire/powf.h`. Compare counter
differences over the same patch interval to measure cache use.

## Euroburo measurements

Median grid DSP on one Euroburo running 5.41, with 128 readings for each
saved patch and configuration. The baseline used the same ZoiB packages
with the SRAM heaps and hooks disabled. POWF was loaded in RAM.

| Patch | Neither | SRAM | POWF | Both |
| --- | ---: | ---: | ---: | ---: |
| 1978 Plate V2 | 75.2% | 54.5% | 64.3% | 43.0% |
| Fragments | 90.6% | 70.35% | 88.5% | 68.0% |

With both packages, Plate V2 hit on every eligible call after warmup.
Fragments hit on 58% and continued to fluctuate. Its observed grid peak
fell from 93.8% to 72.4%. These runs measured DSP load only. They do not
establish audio equivalence or stability across other patches.
