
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

## Automated tests

Run the C tests on Linux with GCC, GNU Make and the zlib development headers.
They run offline without the stock firmware image, Blackfin tools or a pedal.

```sh
make -C src -j4 test
make -C src test/submenu verbose=1
```

Use `test/NAME` for one C runner. The default run saves each runner's output
in `src/.obj/host/test/NAME/NAME.log` and prints it on failure. The submenu
tests run PATCH with simulated stock screen callbacks and graph maintenance.
Verify the actual panel and encoder separately on hardware.

GitHub Actions also runs the CLI tests on pushes and pull requests. To run
both suites locally, install Python 3, pkg-config and JACK development
headers, then run `make -C src -j4 test test/cli`. The CLI tests use a
temporary file for MIDI and require no running JACK server.

On macOS, run `gmake -C src -j4 test/macos`. CI runs this on Apple Silicon
and Intel. It checks both SDK slices against `zoib.h`, exercises ABI 5
and the C suites, and runs the offline NAM and IR tests through the
standalone CLI. Tests verify the CLI signature, system dependencies,
ZIP permissions, port parsing and MIDI packets. A virtual CoreMIDI
pair tests discovery, ping, timeout and panel control without sending to
hardware. Only this last test skips when the MIDI server is unavailable.

Run `make -C src test-windows` with 64-bit Wine to test the Windows CLI
and mock WinMM driver offline. The tests cover port arguments, timed
input, MIDI callbacks, error recovery, binary output and both compilers.
CI runs the same executables on a Windows runner. A real MIDI connection
still needs a pedal for verification.

# Source tree layout

The source tree is split into three distinct parts:

- First there is the modification to the stock firmware, this adds the stage0 bootloader
  that goes look for `\zoib\boot.zbx`, copies that into RAM and jumps to the entry point.

- Second are the packages that run on the pedal. Packages can offer services
  for other packages or implement modules you can use in your patches.

- Third is the host part: a little SDK and cli tool for talking to the packages in the zoia
  over MIDI, and some other infrastructure (for example NAMv2 model pre-cooking)
