# Buffer

Record mono audio for one or more Head modules.

Choose an ID from A through P and use the same ID on each [Head](head.md).
No cable is needed between Buffer and Head. Use only one Buffer per ID.
Duplicate writers mute the readers until the conflict clears.

Each second of audio uses about 188 KiB of SDRAM. Choose the shortest
duration that covers your longest tap. The recording is temporary and
starts empty when you change **max time** or recreate the module. Resizing
happens outside the audio callback. If the ring cannot fit, its readers
go silent. Choose a shorter time to retry. Requires ZBase with audio history.
