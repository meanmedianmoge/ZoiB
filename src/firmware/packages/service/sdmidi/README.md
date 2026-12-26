# SdMidi

Lists, reads and writes files on the SD card over MIDI.

SdMidi shares ZBase's SD backend with the module picker and patch recall.
Use `sdmidi.zpk` from the same build as `zbase.zpk`. If the pedal reports
that the SD card is busy, let the current operation finish and retry.
