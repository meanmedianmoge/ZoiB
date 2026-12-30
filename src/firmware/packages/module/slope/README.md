# Slope Filter

Mono Butterworth low-pass or high-pass with selectable 12, 24 or 48 dB/oct roll-off.

Slope Filter uses function ID 17 (patch type 273). Earlier ZoiB builds
used 15. Older patches using the previous ID can load the wrong
module. Update both packages together and recreate affected patches.

## Install and insert

- To load on startup, copy `slope.zpk` from `extras/` into `/ZOIB/` on the
  SD card alongside ZBase from the same build.
- To load it from the card while ZoiB is running, choose **Load modules from
  SD** in the ZoiB picker, then return to the picker after the scan.
- To try it on a running pedal with ZoiB Monitor and MIDI connected, run
  `zoib install out/extras/slope.zpk` from the repository root. A MIDI
  install lasts until reboot.
- Hold **Shift** and press an empty grid key to open the ZoiB picker, then
  select **Slope Filter**.

## Use the filter

The default is a 24 dB/oct low-pass with a cutoff near 1 kHz and resonance at
zero. Choose **low-pass** or **high-pass** and the slope in **Edit Module**.
The steeper slopes use more DSP.

New instances occupy four consecutive grid blocks in this order.

| Block | Control | Function |
| --- | --- | --- |
| 1 | Audio in | Mono audio input |
| 2 | Cutoff | Logarithmic 20 Hz to 20 kHz, with CV added to the knob setting |
| 3 | Resonance | CV and knob control for the boost around cutoff |
| 4 | Audio out | Filtered mono audio output |

A cutoff CV change of 0.1 shifts the cutoff by about one octave. At zero
resonance, the cutoff is the nominal −3 dB point for all three slopes.
Turning up resonance can add up to 12 dB at cutoff relative to the
zero-resonance response. Leave input headroom when using high resonance.
Both CV controls are smoothed at the audio block rate. For stereo, use one
instance per channel and send the same control CVs to both.

## Euroburo DSP measurements

Each value is the median DSP added by one optimized filter instance, in
percentage points of the pedal's total DSP budget. The fixed test used a
cutoff near 1 kHz and zero resonance. The modulated test fed the filter a
220 Hz saw and used separate sine LFOs at 2.16 Hz and 4.52 Hz. Cutoff swept
roughly 350 Hz to 2.8 kHz and resonance swept from 15% to 85%. The modulated
figures subtract the oscillator and LFOs' DSP usage.

| Slope | Fixed low-pass | Fixed high-pass | Modulated low-pass | Modulated high-pass |
| --- | ---: | ---: | ---: | ---: |
| 12 dB/oct | 2.8 pp | 3.2 pp | 4.7 pp | 5.5 pp |
| 24 dB/oct | 4.7 pp | 5.5 pp | 6.5 pp | 7.5 pp |
| 48 dB/oct | 7.8 pp | 9.0 pp | 10.0 pp | 11.5 pp |

## Upgrade a three-block patch

Patches saved with the original three-block layout retain their output
connections. To enable resonance on one of those instances after loading
the patch, disconnect the original output cables, set **resonance** to
**on** in **Edit Module**, and reconnect the cables to the fourth block.
Leave room for the extra block on the grid.

If you install an update over MIDI while a filter is already on the grid,
insert a fresh instance to use the updated module code.
