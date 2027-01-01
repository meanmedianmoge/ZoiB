# ZoiB - Zoia plus a bit

ZoiB is an unofficial firmware extension for the ZOIA, allowing full control over the box: custom modules, device control through MIDI, anything goes. DSP usage and memory is the only limit.

Using this alt firmware in combination with the ZOIA Librarian (https://github.com/meanmedianmoge/zoia_lib) is recommended, as the app allows for quick installation and management of the extra modules & settings as well as communication of MIDI to perform Live Editing of patches on the hardware while connected.

## Updating to ZoiB 2.6.2

**From 2.6.1**, replace the CLI or SDK for the host fixes. For the full
package update, save edits, power off and back up the card. Copy
`sdcard/zoib/zbase.zpk` and, if installed, `extras/patchmid.zpk` into
`/ZOIB/`. Reboot with the card inserted. Keep your resident firmware,
loader, modules, settings and patches.

[PLAN](doc/packages/plan.md) is an optional experimental cable mixer.
It requires the 2.6.2 ZBase. Test PLAN and UNITY separately. The CLI
now tracks the downloaded parameter values during live edits. The SDK
adds `zoib_patch_params_with_hash()` and retains host ABI 5.

- **CLI users** can replace the executable for their platform and run
  `zoib status`, `./zoib-macos status` or `zoib.exe status` with the usual
  MIDI port selection.
- **SDK users** should rebuild or replace `libzoib` and relink applications
  that embed it. Host ABI 5 is unchanged.
- **ZOIA Librarian** bundles its own SDK. Replacing the standalone CLI
  leaves Librarian’s copy unchanged.

If the host clock reports a time earlier than the start of a reply wait,
the SDK returns `ZOIB_EIO` without retransmitting the request. The pedal
may already have applied the change. Check the active slot and read back
the patch before repeating an edit or transfer.

**From 2.6.0 or 2.5.1**, follow the 2.6.1 upgrade steps below for the
pedal using the 2.6.2 files. Include the new PATCHMID if installed.

## Updating to ZoiB 2.6.1

ZoiB 2.6.1 uses ZPK v4. The resident 5.41 image is unchanged from 2.5.1.

**From 2.6.0**, save edits, power off and back up the card. Update
`zbase.zpk` and `sync_lfo.zpk` from `sdcard/zoib/` and replace
`syncgate.zpk` from `extras/` if installed. Copy both `buffer.zpk` and
`head.zpk` from `extras/` to `/ZOIB/` to try the multihead delay.
Reboot with the card inserted. The loader is unchanged.

**From 2.5.1**, update the loader and packages together.

1. Save your edits. Switch to a patch without custom modules before shutdown
   so recent patch recall can start safely. Power off and back up the card.
2. Move older `.zpk` files out of `/ZOIB/`. Copy the new `boot.zbx` and all
   packages from `sdcard/zoib/` together. Keep your patches, settings and
   assets. Add any desired optional packages from this build's `extras/`.
3. Reboot and check `zoib status`. Use a matching SDK and CLI for installs.
   The 2.5.1 Librarian installer is pinned to the older release. Avoid
   using it to manage this build until its catalogue and pins are updated.

The v4 loader rejects v3 packages. Rebuild third-party modules before using
them. To roll back, restore the backed-up loader and packages together.
Live editing uses [PatchMid](doc/packages/patchmid.md). Remove any standalone
`patch.zpk` before rebooting.

See the [setup guide](doc/README.md) for first installation, MIDI setup
and the CLI. IR Room uses compiled `.ZIR` files. To prepare a WAV, run
`zoib ir compile hall.wav HALL.ZIR` and copy the result to `/ZOIB/`.

## Current additions
Modules
- Repitch, an updated pitch shifter with micro-shift and up to +/- 5 octaves
- Slope Filter, an updated LPF/HPF with 12, 24, and 48 dB/oct slopes (stock uses 6)
- [Sync LFO](doc/packages/sync_lfo.md) with optional phase and swing inputs
- [Transport](doc/packages/transport.md) with optional running, start, stop and reset CV outputs
- [Buffer](doc/packages/buffer.md) and [Head](doc/packages/head.md) for experimental multihead delays with optional Transport sync
- [Poly Pitch](doc/packages/pitchcv.md), an experimental one-to-six-voice pitch detector with optional gates
- [Sync Gate](doc/packages/syncgate.md), experimental quantized gates and start/end triggers
- NAM A2 Lite, an amp and (drive) pedal modeler
- IR Convolution, an IR loader/convolutional reverb
- [I/Q](doc/packages/iq.md), an experimental mono phase splitter for frequency shifting and waveshaping

Settings
- Resume Patch, a setting to load the previously-used patch before power cycle (this overrides the fixed numbered patch load in the stock settings)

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
