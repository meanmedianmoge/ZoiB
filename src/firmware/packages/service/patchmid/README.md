# PatchMid

Exposes Patch operations over MIDI to the `zoib` tool and SDK.

## Live editor

Check `zoib_patch_features` once on connection. With `ZOIB_PATCH_METER`,
use `zoib_patch_meter` for periodic slot and DSP display. It reads the same
counters as `zoib_patch_observe` without walking the graph or allocating a
connection list. Skip busy readings during patch changes. Use a full
observation for edit guards.

With `ZOIB_PATCH_CHECKED_SET`, `zoib_patch_checked_set` compares the active
slot, graph revision, values fingerprint and previous knob or cable gain
before writing. Keep the returned fingerprint for the next edit. On error,
read the patch again before continuing. Older clients keep their existing
PatchMid v3 commands.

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
