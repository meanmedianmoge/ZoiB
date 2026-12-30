# UNITY

Skip gain multiplication on audio cables at exactly 0 dB.

**Experimental, optional, firmware 5.41 only.** UNITY changes the running
audio mixer. Save your edits and mute monitoring before installation. An
incompatible hook can interrupt audio or crash the device.

## Try it in RAM

With Monitor active, run `zoib install extras/unity.zpk`. The optimization
takes effect on the current patch. Measure a few cycles of modulation with
and without UNITY. Power cycle to remove a RAM install. For automatic loading,
copy `unity.zpk` to `/ZOIB/` with the device powered off. Remove it and
reboot to disable it.

UNITY can run alone or with [SRAM](sram.md) and [POWF](powf.md). It checks
the current gain after the firmware selects the ramp path. Ramps and non-unity
gains use stock processing. The shortcut keeps the stock fixed-point
truncation and saturation order when several sources share a destination.
CV connections are unaffected.

Adapted from [zevv’s original UNITY package](https://github.com/zevv/ZoiB/commit/b8b75e680ccfefa32f83c1e6d91cd2a68f0d395b)
using the ZPK v4 guarded jump. The loader checks the mixer instructions
before installing the jump and refuses live replacement.

## Euroburo measurements

Grid DSP on one Euroburo with 5.41. Each cell gives the median and highest
observed reading across 128 samples on the saved patch. The grid meter holds
recent peaks, so these values differ from individual audio block timings.

| Active optimizations | 1978 Plate V2 | Fragments |
| --- | ---: | ---: |
| None | 74.7% / 75.4% | 88.9% / 93.7% |
| UNITY | 74.7% / 75.7% | 88.55% / 94.3% |
| SRAM | 54.0% / 54.6% | 69.0% / 76.8% |
| SRAM + UNITY | 51.8% / 52.9% | 66.85% / 71.7% |
| POWF | 62.9% / 63.4% | 87.95% / 92.3% |
| POWF + UNITY | 63.9% / 64.3% | 87.7% / 93.6% |
| SRAM + POWF | 42.2% / 42.6% | 68.7% / 73.6% |
| SRAM + POWF + UNITY | 39.1% / 39.6% | 65.5% / 71.8% |

In these runs UNITY helped most alongside SRAM and POWF. It lowered the
median by 3.1 percentage points on Plate V2 and 3.2 on Fragments. Without
SRAM, UNITY alone left the Plate V2 median unchanged and adding it to POWF
raised that median by one point.

Each pair used the same SRAM and POWF configuration before and after
installing UNITY in RAM. Inactive builds disabled the corresponding hooks
and extra heaps. The baseline still ran ZoiB. Samples were taken over MIDI
about 55 ms apart plus transfer time. Fragments varies considerably over time.
These short runs measure DSP load only. Audio equivalence and long-term
stability need separate testing.
