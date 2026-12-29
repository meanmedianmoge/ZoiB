# ZoiB - Zoia plus a bit

ZoiB is an unofficial firmware extension for the ZOIA, allowing full control over the box: custom modules, device control through MIDI, anything goes. DSP usage and memory is the only limit.

Using this alt firmware in combination with the ZOIA Librarian (https://github.com/meanmedianmoge/zoia_lib) is recommended, as the app allows for quick installation and management of the extra modules & settings as well as communication of MIDI to perform Live Editing of patches on the hardware while connected.

## Updating to ZoiB 2.5.1

Live editing now works in the patch and page lists and while inspecting
a jack. Return to the grid for patch transfers. Quick refresh reads the
slot and DSP counters directly, and knob and cable gain changes take one
MIDI round trip.

If you already run 2.5.0 or the first 2.5.1 build, save your edits, power
off and back up the card. Replace `/ZOIB/patch.zpk` with the copy from
`extras/`. From 2.5.0, also replace `patchmid.zpk`. Keep the firmware and
bootloader. Reboot after updating the packages.

If you use [IR Room](doc/packages/conv.md), compile each WAV on your computer
before replacing `conv.zpk`. Run `zoib ir compile hall.wav HALL.ZIR` and
copy the result to `/ZOIB/`. Keep the original filename stem so saved patches
find the new response. The release includes [command-line tools for
Linux, Windows and macOS](doc/README.md#the-zoib-cli-and-sdk).

On macOS 11 or later, download [zoib-macos.zip](https://github.com/meanmedianmoge/ZoiB/releases/download/2.5.1/zoib-macos.zip)
or use the same executable in the full release. The signed and notarized
CLI supports Apple Silicon and Intel. Run `./zoib-macos midi list` and
follow the [CoreMIDI setup guide](doc/README.md#macos-midi-setup).
If you already have the 2.5.1 update with I/Q and compiled IR files,
your SD card needs no changes.

## Current additions
Modules
- Repitch, an updated pitch shifter with micro-shift and up to +/- 5 octaves
- Slope Filter, an updated LPF/HPF with 12, 24, and 48 dB/oct slopes (stock uses 6)
- Sync LFO & Transport MIDI
- NAM A2 Lite, an amp and (drive) pedal modeler
- IR Convolution, an IR loader/convolutional reverb
- [I/Q](doc/packages/iq.md), an experimental mono phase splitter for frequency shifting and waveshaping

Settings
- Resume Patch, a setting to load the previously-used patch before power cycle (this overrides the fixed numbered patch load in the stock settings)

## Experiments in source
- [Poly Pitch](doc/packages/pitchcv.md), a one-to-six-voice pitch detector with an adjustable lowest frequency

## Future plans/ideas (no promises)
Modules
- Time-stretch on looper/sampler
- MP3 "Lossy" compression effect
- Wavetable oscillator
- Resonators

Settings
- 14-bit MIDI control?

## Disclaimer

I have personally installed and tested this on my ZOIA and Zebu hardware with zero issues. However, I'd advise to proceed at your own risk. None of this is in any way related to, endorsed by or supported by Empress Effects. Running alt firmware on your ZOIA is a risk, and bricking your hardware requires you to send it to Empress for a paid repair. The developers of this firmware are not liable for damages or repair costs.

[Quickstart and documentation](doc/README.md) -
[Packages](doc/packages/README.md) -
[Building](doc/BUILDING.md) 
