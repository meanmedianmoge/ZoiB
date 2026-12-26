# PatchMid

Exposes Patch operations over MIDI to the `zoib` tool and SDK.

## Transfer active patches

1. Install ZBase and Monitor from the default SD tree. Copy `patch.zpk` and
   `patchmid.zpk` from the same build's `extras/` into `/ZOIB/` and reboot.
2. Connect MIDI in both directions and leave the pedal on its patch grid
   throughout the transfer. Load any custom modules the patch requires
   before sending it.
3. Use `zoib status` to check the connection. Run `zoib patch get before.bin`
   to back up the active patch, including unsaved edits. Use a fresh filename
   because `get` overwrites the destination.
4. Run `zoib patch put edited.bin` to replace the live patch. Check the patch
   on the pedal and use **Save** to store it in the slot.

Run `zoib help patch session` for MIDI port selection and `zoib help patch put` for
replacement and recovery behavior. ZOIA Librarian can also transfer patches
through this service using libzoib with host ABI 5.
[Librarian Live Editor guide](https://github.com/meanmedianmoge/zoia_lib#live-editor-and-midi-test)
