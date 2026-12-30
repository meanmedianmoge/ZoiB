# PatchMid

Captures, edits and replaces the active patch over MIDI for the Librarian, CLI and SDK.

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

1. Install ZBase and Monitor from the default SD tree. Copy `patchmid.zpk` from the same build's `extras/` into `/ZOIB/`. Remove any standalone `patch.zpk` before rebooting.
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

## Live edit checks

You can edit the active patch over MIDI while browsing the patch or page
list or inspecting a jack. Inserting a module or adding a connection keeps
the selected jack on screen. Other edits may return you to the grid.
Finish or cancel the pedal's module option editor before changing modules
or connections. Return to the patch grid for whole-patch transfers.

PatchMid reads the 5.41 cable groups into a fixed list in package RAM.
This keeps interrupts enabled while gathering cables for a revision or
value check. Cable order matches the stock list so existing PatchMid v3
clients keep their edit guards. The list is rebuilt on every check.

## Patch snapshots and replacement

A download captures the current patch as a native 32 KB ZOIA patch file,
including unsaved edits. The parser in the receiving editor must support the
patch's module data to open it as an editable patch.

Before replacing the active patch, ZoiB validates the incoming file and
checks that it can rebuild the current patch for recovery. A successful
replacement resets Undo and running DSP state. Check the result on the pedal
and use **Save** to write it to the slot.

On Euroburo, ZoiB accepts the fixed audio, CV and control modules at their
native panel positions. If the incoming patch omits any of those built-ins,
ZoiB carries them over from the current patch. The incoming patch supplies
the routing. Use a matching PatchMid package from the same build as ZBase.
