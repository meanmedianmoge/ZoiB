
# Quickstart

Build on Linux with GCC, GNU Make and Python 3. The default build includes
the pedal and the Linux CLI and SDK. Install zlib and JACK development
headers and pkg-config for the Linux CLI.

- Find yourself a blackfin GNU toolchain and make sure it's in your `$PATH`.
  Tested with GCC 14.2.0 and binutils 2.42.

- Download the original ZOIA 5.41 firmware and place it in the project root.
  SHA256 `2100bd0278cae2bfe9d099bd066290f28aa35c64508dffdaee052d9f19f14593`

- `make -C src` to build


Build results go to `out/`, `out/sdcard` is what needs to go on your ZOIA SD card.


## Universal macOS CLI

Install Xcode Command Line Tools, Python 3 and GNU Make 4.3 or later
(`brew install make`). Run `gmake -C src macos` for `out/zoib-macos` or
`gmake -C src package/macos` for the executable and `out/zoib-macos.zip`.
The ZIP includes the license and preserves the executable bit. The build
needs no stock firmware, Blackfin toolchain or pedal.

The CLI embeds the SDK and module help. Both slices target macOS 11 or
later and use system frameworks and zlib. Local builds and CI use an ad hoc
signature. See
[macOS MIDI setup](README.md#macos-midi-setup).

### Sign and notarize a Mac release

Run `gmake -C src notarize/macos` from the intended release checkout.
This target builds and tests the CLI, signs a copy with Developer ID
Application, enables the hardened runtime and requests a secure timestamp.
It submits only the standalone CLI and license in a ZIP to Apple.

The target uses the sole valid Developer ID Application identity in the
Keychain. To select one of several identities, set `ZOIA_CODESIGN_IDENTITY`
to its full name from `security find-identity -v -p codesigning`. Set
`ZOIA_NOTARY_PROFILE` to an existing notarytool Keychain profile or use
the default `ZOIA-notary`. For initial setup, run
`xcrun notarytool store-credentials ZOIA-notary` interactively.

The signed binary, submitted ZIP and result are under
`release/macos/<submission-id>/`. Distribute only after Apple reports
`Accepted` and the online ticket check succeeds. Standalone executables
and ZIP files cannot carry a stapled ticket. A Mac may need internet access
when it first checks the download. To check an interrupted submission,
run `xcrun notarytool info <submission-id> --keychain-profile ZOIA-notary`
and verify the extracted executable with
`codesign --verify --strict --all-architectures --check-notarization ./zoib-macos`.

## Windows x64 CLI

Run `make -C src windows` on Linux with the MinGW-w64 x64 compiler and
binutils installed. On Debian, install `gcc-mingw-w64-x86-64-win32`.
The build generates the module catalogue natively and links the bundled
static zlib into `out/zoib.exe`. It needs no pedal, stock image or Blackfin
toolchain. See [Windows MIDI setup](README.md#windows-midi-setup).

## Combined release

Run `make -C src release` on Linux with MinGW-w64 and the pedal inputs
above. The ZIP in `release/` includes `zoib` for the Linux build host,
`zoib.exe` for Windows x64, the SDK sources, documentation and pedal files.

To include macOS, use the same revision on both build hosts. For a
notarized release, copy the accepted `release/macos/<submission-id>/zoib-macos`
to `out/zoib-macos` on Linux. For local testing, the `macos-universal` CI
artifact also supplies an ad hoc build. Pass the path relative to `src/`.

```sh
make -C src release MACOS_CLI=../out/zoib-macos
```

The packager checks both Mach-O executable headers and preserves the
binary and its execute permissions. Omitting `MACOS_CLI` leaves the Mac
binary out even if an earlier build exists in `out/`.

## ZPK v4 packages

Use the same build for `boot.zbx` and all packages. The 64-byte header and
24-byte contract precede the interface records. Bytes 80 and 84 hold the
image offset and count of 16-byte metrics in file-backed DATA. Both fields
are zero when absent. Interface ABI 3 and host ABI 5 are unchanged. The
published 2.5.1 SDK reads v3, so rebuild the host SDK for v4 installs.

The build checks stock firmware, allowed sites, widths, original instructions
and local handlers. The loader validates hook records before relocation and
checks live guards again under the IRQ mask before committing. Direct jumps
use firmware-specific guards. Pointer hooks can redirect only the designated
DSP callback. Required mismatches reject the whole plan. Optional halfword
writes skip changed instructions. The SRAM heap decision runs before the
optional jack write. POWF and SRAM subscribe to MIDI under the final lock
after all required guards pass. Their init routines must remain bounded.

This C port draws on [zevv's v4 format](https://github.com/zevv/ZoiB/commit/5c09563)
and [expanded hooks](https://github.com/zevv/ZoiB/commit/b1c9816). Package code
runs with firmware privileges. Use only trusted packages built for this fork.

### Module function IDs

[The shared registry](../src/shared/zfid.h) defines the raw byte stored in
`opt[7]` for each module. Firmware and the public SDK include this header.
Use the uppercase module directory as the suffix of `ZOIB_FID_*`. Keep
existing assignments permanent and never reuse a retired value.

Reserve **192–223** for ZoiB modules. Slope Filter uses 192 and Poly Pitch
uses 193. Keep upstream IDs for shared modules. The native catalogue and
package builder check the registered package names, including the 8.3
filename `transprt.zpk`. When adding a module, extend the compatibility
fixture in `test/zpk_layout.py` and check the Librarian catalogue with
`make -C src test/librarian`. Third-party packages may still use unassigned
IDs outside the reserved range.

### Multihead delay

The optional [Buffer](packages/buffer.md) and [Head](packages/head.md)
packages use FIDs 17 and 18. Both require a ZBase that exports
`ZHISTORY_v2`. The loader rejects the modules if the service is missing.
Install the matching ZBase before loading the pair. An older development
build assigned 17 to Slope Filter. Check old test patches before loading.

A Buffer owns its SDRAM ring and publishes one block at a time. Head reads
only the preceding block's view and keeps no pointer to the writer between
callbacks. Resizing and release happen in the foreground. Run
`make -C src test/history` to check callback ordering, live resizing,
Transport sync, fractional delays and gain normalization.

## Automated tests

Run the host tests on Linux with GCC, GNU Make, Python 3 and the zlib development headers.
They run offline without the stock firmware image, Blackfin tools or a pedal.

```sh
make -C src -j4 test
make -C src test/zpk test/zpk-layout test/modules test/iq verbose=1
make -C src test/asset test/submenu verbose=1
make -C src test/sdmidi test/zmods verbose=1
make -C src test/patchmid test/patch_transfer verbose=1
```

Use `test/NAME` for one C runner. The default run saves each runner's output
in `src/.obj/host/test/NAME/NAME.log` and prints it on failure.

- `test/zpk` builds synthetic packages and runs the package parser, loader,
  hook checks and interface binding against a simulated resident. It uses
  the stock code bounds generated from the checked-in firmware definitions.
- `test/zpk-layout` checks the Python packer against the field offsets in the
  shared C headers. It also reads a synthetic package with the SDK and checks
  that both readers reject truncated or corrupted files.
- `test/modules` checks Repitch pitch shifts, Transport and Sync LFO timing,
  the response of Slope Filter in both current and legacy layouts, and saved
  module options and jack positions.
- `test/sched` checks callback order, cancellation and rearming.
  `test/history` checks shared data visibility across block boundaries.
- `test/iq` checks I/Q gain, phase and sideband rejection, and verifies that
  Slope Filter and I/Q keep their distinct IDs.
- `test/sdmidi` exercises the SDMIDI v2 service and its SDFS v1 client against
  an in-memory card. SDK tests send framed MIDI requests to the service to
  check package uploads, replacement, read-back and directory paging.
- `test/patchmid` shares the framed MIDI loopback with `test/sdmidi` and
  checks the round trips, wire bytes and patch scans for slot and parameter edits.
- `test/edit_contract` compares SDK and direct PatchMid validation and
  checks the resulting graph changes and write counts.
- `test/patch_transfer` runs SDK uploads and downloads through the MONITOR
  MIDI router and PATCHMID. It checks raw and compressed blocks, zero padding,
  lost replies, checksum failures, activation delays and recovery. A simulated
  PATCH provider holds the live image in memory. Graph ticks advance
  activation independently of status polls. Graph validation and DSP
  activation still need separate testing.
- `test/display` and `test/reset` replay the steps needed by each case so
  a failure can be reproduced in isolation. For example, run
  `src/.obj/host/test/reset/reset -v -t lost_reset_reply_is_not_resent`.
- `test/ir` checks sample rate conversion and WAV decoding for one to four
  channels, including mono duplication and the first two channels of wider files.
- `test/zmods` checks DSP dependencies with synthetic object symbols. The
  pedal build checks the compiled objects too. DSP code can reference stock
  symbols in `MODULE_IO` in `src/build/syms.py`. NAM and IR Room also use
  `fw_free` and `memset`. Keep other firmware calls in adapters.
- `test/asset` checks the NAM and IR Room picker with simulated panel and SD
  callbacks, including saved options, read failures and patch changes mid-scan.
- `test/submenu` runs the PatchMid graph engine with simulated stock screen callbacks and graph
  maintenance. Verify the actual panel and encoder separately on hardware.

GitHub Actions also runs the CLI tests on pushes and pull requests. To run
both suites locally, also install pkg-config and JACK development
headers, then run `make -C src -j4 test test/cli`. The CLI tests use a
temporary file for MIDI and require no running JACK server.

On macOS, run `gmake -C src -j4 test/macos`. CI runs this on Apple Silicon
and Intel. It checks both SDK slices against `zoib.h`, exercises ABI 5
and the C suites, and runs the offline NAM and IR tests through the
standalone CLI. Tests verify the CLI signature, system dependencies,
ZIP permissions, port parsing and MIDI packets. A virtual CoreMIDI
pair tests discovery, ping, timeout and panel control without sending to
hardware. Only this last test skips when the MIDI server is unavailable.

### macOS queue fallback

GitHub-hosted Macs get the first attempt. For owner pushes to this
repository's `master`, a private agent can pick up verification when a Mac
job has waited at least 30 seconds without a runner or steps. The Mac must
be awake with its user logged in. The agent checks every 15 seconds.
Pull requests, other branches and public manual runs stay hosted.

One temporary runner tests the exact master commit on native Apple Silicon
and under Rosetta with an x86_64 build. Both runs must pass virtual CoreMIDI.
The fallback CLI artifact is available in the private run. The public commit
status links to the original hosted attempt.

After a local pass, the agent waits for all other jobs to pass before
cancelling an unassigned queue wait. It reruns **Select macOS verification**
and its dependents. The selector checks the owner-issued result against the
same commit, run and preceding attempt. A test that started and failed on
GitHub cannot be replaced by the local result.

Run `make -C src test-windows` with 64-bit Wine to test the Windows CLI
and mock WinMM driver offline. The mock reports individual tests for
platform I/O, MIDI ports and timed stdin. To isolate a failure, run
`wine src/.obj/host/windows/winmm-test.exe -v -t stdin_line_is_read`
with the test name from the log. The Python suite also checks binary
output, CLI arguments and the NAM and IR compilers.
CI runs the same executables on a Windows runner. A real MIDI connection
still needs a pedal for verification.

### Desktop Librarian integration

The optional `test/librarian` target uses the desktop app's Python backend
and the SDK built from this checkout. With `ZoiB` and `zoia_lib` in the same
parent directory, run the following from the ZoiB root. Use GNU Make
(`gmake` on macOS) and the Python environment with the app's dependencies.

```sh
make -C src test/librarian LIBRARIAN_PYTHON=../../zoia_lib/venv/bin/python
```

For a different layout, set `LIBRARIAN` to the desktop checkout and
`LIBRARIAN_PYTHON` to its Python executable. Relative paths start at `src/`.
The tests use pipes for MIDI and temporary files for backups. They cover
a confirmed send and read-back, an edited Euroburo patch, cancellation,
a competing edit during confirmation and a failed load. No MIDI hardware
or installed SDK is required. The default `test` target runs the native
transfer tests independently of the desktop app.

The integration target also compares saved module layouts with the native
module runner. Set `ZOIB_RELEASE_ZIP` to the absolute path of the matching
release archive to include the shipped descriptor check. Only that check
is skipped when the archive is omitted from this target.

# Source tree layout

The source tree is split into three distinct parts:

- First there is the modification to the stock firmware, this adds the stage0 bootloader
  that goes look for `\zoib\boot.zbx`, copies that into RAM and jumps to the entry point.

- Second are the packages that run on the pedal. Packages can offer services
  for other packages or implement modules you can use in your patches.

- Third is the host part: a little SDK and cli tool for talking to the packages in the zoia
  over MIDI, and some other infrastructure (for example NAMv2 model pre-cooking)

## Inspecting packages offline

Run `zoib pkg info extras/plan.zpk` from the distribution directory. PLAN
requires ZCLEAR v1 with one slot. Compare this with the interfaces provided
by `zoib pkg info sdcard/zoib/zbase.zpk`. The resident build ID must also match.

The ABI 5 extension `zoib_pkg_info_with_interfaces(blob, out, visit, context)`
visits exports first and then imports. Copy any fields needed after the callback.
Returning an error stops enumeration and leaves the output unchanged. A null
visitor gives the same result as `zoib_pkg_info`. Consumers that also support
older SDKs should check for the symbol before calling it. The loader still
checks relocation, hooks, provider availability and memory at installation.
Adapted from [zevv’s package and CLI update](https://github.com/zevv/ZoiB/commit/7d42c0e609).
