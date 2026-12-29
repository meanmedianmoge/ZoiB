# IR Room

Mono to stereo wet. Select an IR in /ZOIB

IR Room convolves a mono send with a stereo impulse response. Mix the wet
returns with your dry signal in the patch. Longer responses use more DSP.
The module is experimental and can use most of the pedal's DSP budget.

## Prepare an impulse response

1. Run `zoib ir compile hall.wav HALL.ZIR` on your computer.
2. Copy `HALL.ZIR` into `/ZOIB/` on the SD card. Use up to eight letters,
   digits, hyphens or underscores before the extension.
3. In IR Room, open **file** and select the compiled response. The default
   is `ROOM.ZIR`. The browser lists up to 128 responses.

The compiler accepts WAV files up to 30 seconds and 64 MiB, sampled at
8–192 kHz. It converts the response to 48 kHz stereo, adjusts the level
and trims the tail to at most four seconds. Mono input feeds both channels.

For patches saved with the WAV version of IR Room, keep the same filename
stem when compiling. A patch that used `HALL.WAV` will look for `HALL.ZIR`.
Keep the original WAV if you plan to use the earlier module again.

## Memory

IR Room allocates the 4 KiB FFT tile and 2 KiB twiddle table separately
to reuse smaller blocks after NAM. Both can use the optional [SRAM](sram.md)
heaps or fall back to SDRAM. Check the peak output and the grid DSP meter
with the longest response you plan to use. A successful load does not
guarantee enough processing time for every audio block.
