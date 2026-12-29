# ZBase

Registers ZoiB modules and provides shared timing and clock services. This is
an essential core package you always need on SD.

## Resume the last patch

**Resume patch** is off by default. Hold **Shift**, press an empty grid key,
then scroll to **Resume patch** at the bottom of the ZoiB picker. Click the
encoder to edit, turn it to choose **On** or **Off**, and click again to save.
Wait for **Saving** to clear and check that the row shows your setting.
Press **Back** to cancel while editing.

ZoiB records the slot after a successful patch load, including MIDI Program
Changes. It waits at least a quarter second after a load before writing.
At boot it uses the latest valid record in `/ZOIB/RESUME0.DAT` and
`/ZOIB/RESUME1.DAT`. With the setting off or no valid saved slot, the pedal
uses its configured **Start Patch**. If power is cut during a write, the
previous valid record may be used.

If the card is temporarily unavailable at boot, the pedal starts on
**Start Patch**. ZoiB retries a failed read or save up to three times at
one-second intervals, checking both records before writing again. A later
successful patch selection starts another round if needed. Recovery leaves
the current patch playing and preserves the previous saved slot until you
choose a patch. If the SD service has stopped for safety, reboot the pedal.

Keep the ZoiB card inserted while using this setting. It recalls the stored
patch in that slot. Use the pedal's **Save** command to keep any edits before
shutting down. If you replace the internal patch bank, startup recalls the
patch now assigned to the recorded slot.

## Load modules from SD

Put the module `.zpk` files in `/ZOIB/` on the mounted FAT32 card. Hold
**Shift**, press an empty grid key, then choose **Load modules from SD** near
the bottom of the ZoiB picker. The pedal reports new, updated, unchanged,
and failed packages. For failures it shows the first affected filename and
error code. Press **Back** during a scan to stop after the current SD
operation finishes. Keep the card inserted until then.

The picker loads module packages built for the running ZoiB firmware, with
dependencies supplied by packages already in RAM. It skips other package
types. A different on-card version of a module replaces the version in the
picker if the module's package supports live replacement. Instances already
in the patch keep their original code. Insert a fresh instance to use the
update. Deleting a file from the card takes effect at the next boot. Put
system and service packages on the card before booting to load them.

The picker checks the stock SD filesystem before opening the loading
screen. If a card is present and the filesystem is idle, the picker tries
the stock mount sequence automatically. **SD not mounted**, **SD busy -
retry**, and **SD mount failed** leave the picker open on the same row.

### Update an existing ZoiB installation

For an installation already running the matching ZoiB firmware image, copy
the new `boot.zbx` and `zbase.zpk` from `sdcard/zoib/` to `/ZOIB/`. If you use
SdMidi, NAM, or IR Room, update `sdmidi.zpk`, `nam.zpk`, or `conv.zpk` from
the same build's `extras/`. These packages share ZBase's SD backend. In a
source build, find `sdcard/` and `extras/` under `out/`.

Boot once with the updated SD files and keep the firmware `.bin` off the
card root to avoid a re-flash. Subsequent module loads through the picker
work without rebooting or connecting MIDI.
