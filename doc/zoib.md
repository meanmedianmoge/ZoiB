zoib(1) -- Control a ZoiB pedal over MIDI
========================================

See the [ZoiB quickstart](README.md) for firmware setup and the
[package guide](packages/README.md) for installation requirements.

This reference shows the Linux commands. On macOS, see
[macOS MIDI setup](README.md#macos-midi-setup) and run
`./zoib-macos manual` for the CoreMIDI version. For Windows x64, see
[Windows MIDI setup](README.md#windows-midi-setup) and run
`.\zoib.exe manual` for the WinMM version.

<!-- BEGIN zoib manual -->

## SYNOPSIS

    zoib <command> [options] [args]
    zoib help [options] [<command> [<subcommand>]]

* `-a, --all`: show complete help for all commands

Replace `<name>` with a value. Brackets mark optional arguments,
a vertical bar separates alternatives and `...` allows repetition.
Omit the brackets and angle brackets when typing a command. Pass
option values as `--name value` or `--name=value`. Use `--` before
a filename that starts with a dash.

## GETTING STARTED

Use `zoib` to inspect a pedal, control its panel and edit the active patch.
For MIDI requests, boot ZoiB with MONITOR active. Run `zoib midi list`,
choose the pedal's port and check the active packages with `zoib status`.
Substitute your device path in this example.

    zoib --dev /dev/snd/midiC1D0 status

Set `ZOIB_DEV` to reuse that port. With no selection the CLI uses the first
raw MIDI port. Use `zoib help` or `zoib help patch commands` offline.
NAM and IR compilation also work without a pedal.

## GLOBAL OPTIONS

* `-d, --dev <device>`: Raw MIDI path, unix:PATH or 'jack:SOURCE\|DESTINATION' (ZOIB_DEV; default: first raw port)
* `-c, --channel <n>`: Panel MIDI channel, 1..16 (default: 1)
* `--tries <n>`: Total attempts, 1..1000 (default: 5)
* `-t, --timeout <seconds>`: Reply timeout, 0.001..60 (default: 0.5)
* `-h, --help`: show help
* `-v, --verbose`: MIDI byte trace on stderr

## COMMANDS

* `zoib ping [options]`: monitor request and reply

* `zoib status [options]`: firmware, counters and active packages

* `zoib metrics [options] [<filter>]`: package and live module metrics

Filter by a case-insensitive substring of PACKAGE.name. Missing services are skipped.
POWF and SRAM report counters. NAM and CONV use PATCHMID CV outputs.
Instance rows include the graph index and page:cell, all zero based.

* `zoib reset [options]`: reboot the pedal

Save the patch and wait for SD activity to finish first. Reboot interrupts
audio and discards unsaved edits and RAM-only package installs.
The CLI sends reset once and checks for restart for about 30 seconds.
After a timeout, check the pedal with zoib status before trying again.

* `zoib install [options] <file>...`: install one or more .zpk packages in RAM

Install dependencies first. A RAM install lasts until reboot. To load
packages at startup, copy matching files to /ZOIB/ on the SD card.

### zoib midi

MIDI ports

Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.
JACK device order: pedal output, pedal input

* `zoib midi list [options] [raw|jack]`: MIDI sources and destinations (default: raw)

### zoib sd

SD files in /zoib

Requires MONITOR, ZBASE and SDMIDI. Use 8.3 filenames in /ZOIB/ and a
reply timeout of at most 0.5 s. Transfers are limited to 16 MiB.
After an idle card change, check that the pedal has mounted the card.
Keep it inserted and stay out of the SD menu during transfers.

* `zoib sd ls [options]`: filenames and sizes

* `zoib sd stat [options] <name>`: file size

* `zoib sd rm [options] <name>`: permanently delete one file from /ZOIB/

* `zoib sd get [options] <name> <file>`: copy an SD file to a new local file

* `zoib sd put [options] <file> [<name>]`: create or overwrite an SD file (default name from local file)

### zoib panel

front panel

* `zoib panel display [options]`: show the pedal's OLED on the host

  * `-f, --format braille`: snapshot (default)
  * `-f, --format y4m`: stream, 10 fps

Requires MONITOR and PANEL. Run zoib panel display in a UTF-8 terminal
for a single Braille snapshot. The y4m format writes a 128x64 grayscale
video stream to stdout. Pipe it to a player such as ffplay.

    zoib panel display -f y4m | ffplay -f yuv4mpegpipe -i -

* `zoib panel state [options]`: LEDs and handlers (requires panel.zpk)

* `zoib panel press [options] <key>...`: chord press, reverse-order release

keys: 0..39, shift, back, page-left, page-right, encoder-push, stomp-left, stomp-middle, stomp-right
gestures: unacknowledged MIDI CC; shift precedes other keys

* `zoib panel down [options] <key>`: key held until 'up'

* `zoib panel up [options] <key>`: key release

* `zoib panel turn [options] <detents>`: encoder rotation (-64..63)

* `zoib panel stomp [options] left|middle|right`: footswitch press and release

* `zoib panel bypass [options] engage|bypass|toggle`: bypass state change

### zoib patch

* `zoib patch [options]`: read commands from stdin and write patch events to stdout

Requires MONITOR, ZBASE, PATCH and PATCHMID. Live edits work in the
patch and page lists and while inspecting a jack. Finish or cancel
the module option editor before changing modules or connections.
Return to the patch grid for get and put. Neither command saves a slot.
Use Save on the pedal to keep changes. For offline help, run
zoib help patch commands.

* `zoib patch get [options] <file>`: write the live patch to a 32768-byte file, overwriting the target

* `zoib patch put [options] <file>`: replace the live patch from a trusted 32768-byte file, discarding unsaved edits

### zoib nam

compile A2-Lite model

48 kHz A2-Lite or a container with one Lite model.
Use --peak-db -12 only if the signal at the NAM input stays below -12 dBFS.
This improves quiet-signal precision. Louder peaks may clip internally.
Copy the result to /ZOIB/ on your SD card.

* `zoib nam compile [options] <capture.nam> <file.ZNA>`: prepare a new A2-Lite file for SD

  * `--peak-db <dBFS>`: Expected input peak, -18..0 (default: 0)

### zoib ir

compile impulse response

8-192 kHz WAV, max 30 s and 64 MiB. Output is up to 4 s at 48 kHz.
Copy the result to /ZOIB/ on your SD card.

* `zoib ir compile [options] <impulse.wav> <file.ZIR>`: prepare a new IR file for SD

## DEVELOPER COMMANDS

### zoib live

native DSP modules

* `zoib live list [options]`: function IDs, options and jacks

* `zoib live run [options] <fid>`: single module at 48 kHz

  * `-b, --backend <name>`: Audio backend (default: jack)
  * `-n, --name <name>`: Audio client name
  * `-o, --option <index>=<n>`: Module option (repeatable)
  * `-k, --knob <index>=<n>`: Initial knob value, 0..65535 (repeatable)

Start JACK at 48 kHz. Run zoib live list and use the number before
the module name as its function ID (FID). Options and jacks have
separate zero-based indices. For -o use the option index and a listed
choice number. For -k use an enabled CV input's jack index and a value
from 0 to 65535. Check any option conditions on that jack.

While running, type knob 1=32768 to change jack 1, or quit to stop.
This example runs Slope Filter in high-pass mode with cutoff at midpoint.

    zoib live run 17 -o 0=1 -k 1=32768

## EXIT STATUS

* `0` Success. In an interactive patch session, check each response for
  `error` or `busy` even if the process exits successfully.
* `1` I/O, transport or other failure.
* `2` Invalid command or argument, including an out-of-range file size.
* `3` Reply timeout. Check the pedal before repeating a write.
* `4` Request refused, resource busy, missing package or unsupported input.
* `5` Integrity check failed.

<!-- END zoib manual -->
