# ZoiB - Zoia plus a bit

ZoiB is an unofficial firmware extension for the ZOIA, allowing full control over the box: custom modules, device control through MIDI, anything goes. DSP usage and memory is the only limit.

Using this alt firmware in combination with the ZOIA Librarian (https://github.com/meanmedianmoge/zoia_lib) is recommended, as the app allows for quick installation and management of the extra modules & settings as well as communication of MIDI to perform Live Editing of patches on the hardware while connected.

## Current additions (v2.5.0)
Modules
- Repitch, an updated pitch shifter with micro-shift and up to +/- 5 octaves
- Slope Filter, an updated LPF/HPF with 12, 24, and 48 dB/oct slopes (stock uses 6)
- Sync LFO & Transport MIDI
- NAM A2 Lite, an amp and (drive) pedal modeler
- IR Convolution, an IR loader/convolutional reverb

Settings
- Resume Patch, a setting to load the previously-used patch before power cycle (this overrides the fixed numbered patch load in the stock settings)

## Future plans/ideas (no promises)
Modules
- Time-stretch on looper/sampler
- MP3 "Lossy" compression effect
- Wavetable oscillator
- Resonators
- Polyphonic pitch detection?

Settings
- 14-bit MIDI control?

## Disclaimer

I have personally installed and tested this on my ZOIA and Zebu hardware with zero issues. However, I'd advise to proceed at your own risk. None of this is in any way related to, endorsed by or supported by Empress Effects. Running alt firmware on your ZOIA is a risk, and bricking your hardware requires you to send it to Empress for a paid repair. The developers of this firmware are not liable for damages or repair costs.

[Quickstart and documentation](doc/README.md) -
[Packages](doc/packages/README.md) -
[Building](doc/BUILDING.md) 
