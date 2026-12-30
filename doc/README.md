# ZoiB

[Disclaimer](../README.md#disclaimer) · [Modules](packages/README.md) · [Building](BUILDING.md)

## Quickstart

- Unzip the release and copy the contents of `sdcard/` to the root of your
  SD card. You should see `eezo0541.bin` and the `zoib/` folder at the root.

- Reboot your ZOIA, this will install the patched firmware. After booting, ZoiB
  will load all other packages from SD card into memory.

- Hold shift while hitting one of the empty buttons on the grid  (the top row
  and left and right bottom corners cant be used becuase these already have a
  special function. just pop in the new module somewhere else and move it)

## Introduction

ZoiB is a little ecosystem to extend the ZOIA firmware with new code. The
standard zoia firmware comes with a fixed set, ZoiB allows you to add
additional new modules from the SD card. This is how it works:

- The ZOIA normally starts in the "Blackhorn" bootloader: it copies the
  firmware from flash into RAM, and start it from there. Flash size is limited,
  and Empress already pushes it to the max: it's stuffed, hardly any room for
  new code. There is *plenty* of RAM in the box though, so if only there was a
  way to get extra code into RAM, the Zoia could do a lot more tricks.

- ZoiB brings in a slightly altered firmware image, based on the upstream
  `eezo0541.bin`. This image has a tiny little thing built in that does nothing
  on a normal ZOIA - unless you put some special files on the SD card: it looks
  for the ZoiB first stage bootloader on SD (`\zoib\boot.zbx`), and if its
  there, copies it into RAM and jumps to it. That's all it does. From there it
  basically has full control over the pedal, as it is now running this new
  code, inside the same box's chip.

- Once the first stage bootloader is in and has control, it goes out and looks
  on the SD card for "ZoiB packages" in the `\zoib` directory. A package is a
  file that pulls in some code into the running system and then can "hook" it
  into the running firmware in various places: it can register new modules,
  hook into the MIDI receive path, register itself to the main event loop. It
  can basically go sit anywhere and do anything the firmware can do itself;
  inserting a `jmp` is all it takes to make a hook. The hard thing is to figure
  out where these hooks need to go and how to interface with the rest of the
  system. This kind of work is not new but used to take lots and lots of time,
  fiddling, reading, and understanding. This tedious work gets done by AI these
  days, speeding up the process beyond what was thought possible.

- ZoiB packages can have dependenies on each other packages: for example one
  package can bring in the MIDI-remote-control hook, while another one allows
  SD card access over midi, or updating live patches over MIDI. The latter two
  depend on the first, so the system will make sure the MIDI hook gets loaded
  first before the other two.

This is all there is to it, these building blocks allows dynamic growing of the
software running on the box. Loading code, hooking it in. All of this should be
pretty much safe: the built in bootloader always has the last say over what is
running: if any of this would crash the ZOIA firmware, a hard reset into the
bootloader with the original firmware on SD should always be able to recover
the box to its original state. Thank you Empress, for choosing for the
classical, proven bootloader method for flashing.



## Usage

This part of the doc tries to explain how to use this stuff. It's not too hard
and should be more or less safe.

### Installation

Initial installation is two parts: flash your ZOIA with the updated firmware, and
copy the ZoiB files on your SD card so the firmware can find them.

- The first step works just the same as the stock firmware: copy the firmware
  image to the root of your SD card and reboot: the boot loader picks it up and
  flashes. Make sure to delete or remove the file when you are done (or do a
  'hide firmware' in the settings menu) to prevent the ozia from flashing the
  same firmware every boot

- Copy `sdcard/zoib/` to `/ZOIB/` on the card. Keep `boot.zbx` there:
  the firmware runs it to load the `.zpk` packages into RAM. To enable an
  optional package, copy it from `extras/` into `/ZOIB/` alongside its
  dependencies. Use files from the same release.

- The last step is using the new modules in your patches. For this, you pop in
  a new module almost like the stock modules, but instead you hold the shift
  button when choosing a button on the matrix. Yes, some buttons are reserved:
  the top row, back, info and settings buttons can not be used. Just
  instantiate somewhere else on the grid and move your module later if you want
  it on the top row.

## The ZoiB CLI and SDK

Use the [zoib command reference](zoib.md) to choose a MIDI port, check
which packages are running and control the panel. Start with `zoib midi list`
and `zoib status`. See the [package guide](packages/README.md) for the
files and dependencies each feature needs.

- **Inspect [package metrics](metrics.md).** Run `zoib metrics` for POWF,
  SRAM, NAM and IR Room diagnostics. Use `zoib metrics sram` to read only
  the extra heaps.
- **Edit the active patch.** Run `zoib patch` to change modules, knobs
  and connections over MIDI. You can keep browsing the patch or page
  list or inspecting a jack. Finish or cancel the module option editor
  before changing modules or connections.
- **Back up or replace a patch.** Return to the grid. Use
  `zoib patch get before.bin` to capture unsaved changes. This overwrites
  the local file. `zoib patch put before.bin` replaces the live patch,
  discarding any changes made since the backup. Check the result before
  using Save on the pedal.
- **Transfer files.** The `zoib sd` commands work with short filenames
  in `/ZOIB/` on a mounted FAT32 card. Leave the card in place until the
  transfer completes.
- **Prepare audio assets offline.** Use `zoib ir compile room.wav ROOM.ZIR`
  for IR Room or `zoib nam compile amp.nam AMP.ZNA` for a 48 kHz A2-Lite
  capture. Copy the resulting files to `/ZOIB/` on the card.

ZOIA Librarian's **Live Editor** uses the same patch transfer service.
For your own application, see `sdk/include/zoib.h` in the release or
`src/host/libzoib/include/zoib.h` in the source tree. The header documents
the MIDI and timing callbacks, patch operations, display polling and
offline asset compilers in `libzoib`.

### macOS MIDI setup

In Terminal, open the folder containing `zoib-macos`. The same executable
runs on Apple Silicon and Intel Macs with macOS 11 or later.

```sh
./zoib-macos midi list
./zoib-macos --dev coremidi:-123,456 status
```

Replace `-123` with the input ID **from** the pedal and `456` with the
output ID **to** it. Keep any minus signs. CoreMIDI IDs can differ from
the port numbers on the interface. The CLI requires both IDs. To reuse
the pair in this shell, run `export ZOIB_DEV=coremidi:-123,456` with your
IDs. Run `./zoib-macos ping` to check the connection.

Use `./zoib-macos manual` for the Mac commands. Patch editing, panel
control and file transfers use MIDI. Help and NAM and IR compilation
work offline. The local JACK audio runner is Linux-only.

### Windows MIDI setup

Open PowerShell in the extracted release folder. List the MIDI ports, then
use the input ID that receives from the pedal and the output ID that sends
to it. Replace `2,10` with your IDs.

```powershell
.\zoib.exe midi list
.\zoib.exe --dev winmm:2,10 status
```

Set `$env:ZOIB_DEV = 'winmm:2,10'` to reuse the pair in this shell.
Run `.\zoib.exe manual` for the Windows commands. Patch editing and
offline NAM and IR compilation work on Windows. The local `zoib live`
DSP runner and JACK audio capture require Linux.
