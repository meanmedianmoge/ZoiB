# ZoiB architecture

Use this map alongside the current source. It starts from the [2.6.1 baseline](https://github.com/meanmedianmoge/ZoiB/commit/053820faae10ebf4b26fad1093a5cefb28bafc1c). See [build prerequisites](../BUILDING.md) and the [PatchMid service notes](../packages/patchmid.md) for additional detail.

## Where behavior lives

| Area | Start here | Responsibility |
|---|---|---|
| Build | [src/Makefile](../../src/Makefile), [host tests](../../src/host/test.mk) | Build targets, runner composition and optional integration |
| Startup | [stage 0](../../src/firmware/boot/zoib.c), [stage 1](../../src/firmware/boot/stage1.c) | One-time startup, discovery, planning and load reporting |
| Packages | [graph](../../src/firmware/boot/zgraph.c), [installer](../../src/firmware/boot/install.c), [loader](../../src/firmware/zpk/load.c) | Resolve order, manage installation state, preflight and relocate |
| Module identities | [zfid.h](../../src/shared/zfid.h), [build parser](../../src/build/fids.py) | Shared saved IDs and package ownership checks |
| Native work | [scheduler](../../src/firmware/boot/sched.c), [module packages](../../src/firmware/packages/module) | Deferred callbacks and DSP modules |
| Host transport | [session.c](../../src/host/libzoib/session.c), [wire](../../src/shared/wire/zlink.c) | I/O callbacks, request sequence, framing and reply handling |
| Host patch API | [patch.c](../../src/host/libzoib/patch/patch.c), [graph.c](../../src/host/libzoib/patch/graph.c) | Requests, typed replies, image transfer, polling and graph decoding |
| Firmware service | [patchmid.c](../../src/firmware/packages/service/patchmid/patchmid.c) | Command decoding, snapshot or upload staging, tickets and activation replies |
| Native graph | [patch.c](../../src/firmware/packages/service/patchmid/patch.c), [edit.c](../../src/firmware/packages/service/patchmid/edit.c), [wires.c](../../src/firmware/packages/service/patchmid/wires.c) | Stock 5.41 access, patch jobs, graph scans, structural mutation and cable traversal |

## Boot and package lifetime

Stage 0 records its own result. Stage 1 separately discovers packages, plans metadata, resolves interfaces and runs the dependency graph. Among ready nodes the graph selects by name. A failed provider blocks dependents. Independent packages can still load. Inspect per-node results as well as the graph return code.

Stage 1 rereads each selected package and compares the header and contract with discovery. Provisional storage can have been written before this comparison. The lower ZPK loader validates its relocation and hook plan before copying, zeroing, relocating and synchronizing code. Keep provisional storage, loaded code and published interfaces distinct. See [binding tests](../../test/zpk.c) for the ordering of checks, initialization and publication.

The installer serializes work with a busy guard. A matching retained header starts a retry check. Full agreement is still required. The runtime module admission path checks kind, hooks, exports, initialization and the ZMOD requirement. Do not generalize this path to every boot package.

## Module identities and timing

Saved opt[7] is a raw function ID. The header defines current, reserved and retired IDs. The build parser derives package filenames from enum suffixes. Keep raw IDs separate from SDK type codes and display names. For new modules, verify registration conflicts, existing patch fallback, nondefault option order, jack order and saved-state length. Check the Librarian inventory and generated schemas against the same release.

The scheduler maintains deadline order with FIFO ties. Dispatch detaches eligible work before callbacks. A callback may cancel another ready item or arm new work for a later dispatch. Nested dispatch returns immediately. Preserve these semantics when changing queue representation.

[sd_history.c](../../src/firmware/packages/module/sd_history.c) delegates to ZHISTORY v2. Buffer and Head behavior depends on the block boundary, writer lifetime and ring validity. [History tests](../../test/history.c) exercise wrap, writer conflict, gaps, recreation and live resize. [Module tests](../../test/modules.c) cover Sync LFO phase and swing. Native execution establishes functional expectations. Target profiling establishes headroom.

### Optional cable planning

[PLAN](../../src/firmware/packages/system/plan/plan.c) compiles destination and source steps after stock cable maintenance. Its 1,024 entries use 8 KiB of package RAM. The foreground pass is bounded and throttled to one attempt per 16 million cycles. The audio pass uses stock mixing while dirty, building, ramping or over capacity. Measure both blank and connected patches on target before drawing performance conclusions.

Only PLAN retains jack addresses for mixing. Never retain wire or list cursors. Insert, strength, disconnect and jack deletion invalidate before mutation. [ZBASE](../../src/firmware/packages/system/zbase/resume.c) owns the sole graph clear hook and advances ZCLEAR v1 before teardown. PLAN checks that generation before using any endpoint and again before publishing a build. Keep PATCHMID on the native graph tick. The SD loader and resident format are unchanged.

## Transport and deadlines

The [SDK exchange loop](../../src/host/libzoib/session.c) reuses the encoded frame on a local receive timeout. A new API call starts another operation. Count physical sends separately from device mutations. The [activation loop](../../src/host/libzoib/patch/patch.c) checks its 15-second budget between exchanges after the first pending reply. An in-flight exchange may complete across the deadline. Preserve the distinction between clock errors and ordinary timeouts.

## PatchMid request paths

### Snapshot polling

The CLI [session](../../src/host/zoib/session.c) owns its incremental patch view. Cache the fingerprint from `zoib_patch_params_with_hash` after both observations agree on slot and graph revision. The SDK hashes the actual PARAMS records in firmware traversal order before sorting for visitors. The returned hash is valid only after every visitor succeeds. Existing clients may keep using `zoib_patch_params`. Both CLI and firmware check sequencer SAVE limits on resolved options via [zpatchoptions.h](../../src/shared/zpatchoptions.h).

### Checked knob or cable write

The SDK packs slot, revision, values guard, expected setting, requested setting and one or two port triples. Firmware observes state, checks guards, resolves the native parameter and compares its previous value. It writes once and observes again. The host verifies the returned endpoints and setting before adopting the next values guard.

A post-write failure can leave the host uncertain. Read current state before another edit. A raw knob spans 0–65535. Cable gain spans 0–11200 with unity at 10000. Explicit zero and omitted gain have different meanings.

### Structural edit

The SDK encodes operation, revision, ports, type, option mask and optional extension. The service decodes it. Native mutation checks current graph and constraints. Some changes complete immediately. Others drain at a graph tick. Use file jack numbers when crossing the boundary. A native list index can differ. The graph revision describes structure and the values guard tracks knob and cable settings separately.

### Whole patch replacement

| Step | Owner and observable result |
|---|---|
| BEGIN | SDK validates image size. Service starts an upload. Native begin captures the current recovery image, slot and configuration guard. |
| DATA and BLOCK | Fragments accumulate under a ticket. The service validates chunks and counts. |
| COMMIT | Service checks completeness and integrity. Native replacement validates, recaptures recovery state, checks slot and guard, preserves Euro panel state and starts teardown. |
| PENDING | The job borrows staged bytes. Graph ticks advance the job. STATUS observes it. The SDK checks ticket consistency and elapsed time. |
| Terminal result | Success, supersession, restoration or loss. A host timeout alone does not release the firmware job or prove failure. |

A transport sequence identifies an exchange. A ticket identifies staged work. A slot identifies the active patch location. Keep all three distinct. SDK retries after local receive timeout reuse a frame. A new API call can create a new operation.

The separate Librarian owns user-facing backups, confirmation and desktop document history. Firmware recovery is temporary. Completing a Live operation is distinct from saving on the pedal.

## Test map

Run these commands from the repository root with GNU Make. On macOS use `gmake` in place of `make`. Start with the targets for the changed subsystem.

~~~sh
make -C src test/plan test/resume test/patch_cache
make -C src test/clock test/patchmid test/edit_contract test/patch_transfer test/patch_wires test/submenu
make -C src test/zpk test/zpk-layout test/load_sd test/function_id
make -C src test/sched test/history test/modules test/zmods
make -C src test
~~~

- [PLAN](../../test/plan.c) covers ordered saturation, ramps, capacity, tick wrap and invalidation. [Patch cache](../../test/patch_cache.c) covers turn-and-return and slot changes during downloads. The edit contract suite compares the actual parameter and observation fingerprints.
- [Checked writes](../../test/patchmid.c) distinguish stale input from failed observation after a write. [Edit validation](../../test/edit_contract.c) compares SDK loopback and direct service requests, including wire bytes, guard checks and actual mutations.
- [Transfers](../../test/patch_transfer.c) advance activation with graph ticks independently of STATUS. [Native graph tests](../../test/submenu.c) check panel focus, replacement guards and restoration using a [stock image fixture](../../test/stock/patch_image.h).
- [Boot cases](../../test/boot_plan.h) run under [test/zpk](../../test/zpk.c). Check publication and dependency results when metadata or discovery order changes.
- [Scheduling](../../test/sched.c) covers equal deadlines, cancellation and rearming. [History](../../test/history.c) checks the block visible to readers. [Module fixtures](../../test/modules.c) expose default and nondefault saved layouts to the desktop tests.

### Desktop integration

The optional [Librarian target](../../test/librarian.py) needs a separate desktop checkout and its Python environment. It uses the newly built SDK and compares native layouts with desktop records. Set `ZOIB_RELEASE_ZIP` to the matching archive to include shipped descriptors. Without it, that check is skipped.

~~~sh
ZOIB_RELEASE_ZIP=/absolute/path/to/release.zip make -C src test/librarian \
    LIBRARIAN=/absolute/path/to/zoia_lib \
    LIBRARIAN_PYTHON=/absolute/path/to/python
~~~

Check the actual packaged desktop library and resources separately. Keep host, target build and physical device results distinct.

### Offline package inspection

[Monitor](../../src/host/libzoib/monitor.c) shares ZPK validation between RAM delivery,
`zoib_pkg_info` and `zoib_pkg_info_with_interfaces`. The latter visits borrowed
records after metadata and checksum validation. [Package commands](../../src/host/zoib/cmd_pkg.c)
use that API for offline inspection. The parser maps `install` to `pkg load`.
Keep [help and the manual](../../src/host/zoib/usage.c) derived from command descriptors.
Run `make -C src test/zpk-layout` for visitor behavior and `make -C src test/cli`
on Linux for command discovery. The macOS and Windows runners also exercise
offline inspection and the alias.
