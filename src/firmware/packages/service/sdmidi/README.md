# SdMidi

Lists, reads, writes and deletes files on the SD card over MIDI.

SdMidi shares ZBase's SD backend with the module picker and patch recall.
Use `sdmidi.zpk` from the same build as `zbase.zpk`. If the pedal reports
that the SD card is busy, let the current operation finish and retry.

`zoib sd rm ROOM.ZIR` permanently removes one writable file from `/ZOIB/`.
Use a single 8.3 filename without paths or wildcards. Back up the file first.
Deletion requires updated ZBase and SdMidi packages. It does not unload a
running package or remove references from patches.

Keep power and the card connected until the command finishes. The operation
empties the file before removing its directory entry. An interruption can
leave an empty file. If the command times out, check the card before retrying.
