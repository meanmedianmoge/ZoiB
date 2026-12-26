# Patch

Captures, edits and replaces the active patch.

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
the routing. Use a current Patch package from the same build as ZBase.
