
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


## Windows x64 CLI and releases

Run `make -C src windows` on Linux with the MinGW-w64 x64 compiler and
binutils installed. On Debian, install `gcc-mingw-w64-x86-64-win32`.
The build generates the module catalogue natively and links the bundled
static zlib into `out/zoib.exe`. It needs no pedal, stock image or Blackfin
toolchain. See [Windows MIDI setup](README.md#windows-midi-setup).

Run `make -C src release` with both CLI toolchains and the pedal inputs
above. The ZIP in `release/` includes `zoib` for the Linux build host,
`zoib.exe` for Windows x64, the SDK sources, documentation and pedal files.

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

On macOS, install the Xcode command line tools, Python 3 and GNU Make 4.3
or later (`brew install make`). Run `gmake -C src -j4 test/macos` to build
a universal `libzoib.dylib` and check its arm64 and x86_64 exports against
`zoib.h`. CI runs on both Apple Silicon and Intel. Each runner loads the
native library, checks ABI 5 and runs the C suites and the offline NAM
and IR compiler tests. The compiler tests use a small command driver
linked to the SDK. They need no MIDI device, JACK or firmware image.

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
