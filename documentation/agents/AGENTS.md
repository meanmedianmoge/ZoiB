# Working on ZoiB

Applies to the firmware, build tools, CLI, host SDK and tests. Read the relevant section of [ARCHITECTURE.md](ARCHITECTURE.md) and the current source before changing behavior.

## Find the existing path

1. Check the working tree and preserve unrelated edits. Trace one operation from caller to owner and back, including error handling and tests.
2. Search by public function, wire opcode, package ID or interface name. Look for an existing test runner, fake clock, loopback provider or fixture. Extend it first.
3. Explain any new implementation in terms of a constraint the existing one cannot satisfy. Keep cleanup separate from behavior changes. Remove superseded code when callers migrate.
4. Treat hardware-specific comments as evidence to investigate. Preserve vendor layout, interrupt, cache and timing assumptions until verified on the relevant target.

## Protect device and host contracts

- Keep wire operation values, widths, byte order, optional fields, error meanings and capability checks compatible. Check both SDK encoding and service decoding. Preserve compile-time assertions and legacy feature fallback.
- Distinguish retransmitting an identical frame under existing session rules from starting a new operation. Never wrap an uncertain edit or upload in a fresh retry. Reconcile with device state.
- Keep graph revision, values, expected old value, slot and transfer ticket distinct. A failure after a write can leave the device changed. Publish output guards only after validating the reply.
- Preserve the staged image until activation releases it. Graph progress belongs to the firmware tick. Polling observes progress. Keep supersession, restoration and unrecoverable failure distinguishable.
- Resolve native ports afresh. Avoid retaining graph pointers across ticks. Preserve native cable order and gain ramps. Keep heap allocation, blocking I/O and unbounded work out of audio callbacks. Report timing and memory impact for changes in constrained paths.
- Preserve package preflight, build compatibility checks, dependency ordering, admission checks and publication order. Keep the existing distinction between boot installation and runtime delivery.
- Use src/shared/zfid.h for saved function IDs. Never recycle retired IDs or renumber shipped ones. Respect the reserved range and the format parsed by src/build/fids.py. Check layout and saved-patch implications separately.
- Treat the desktop Librarian as a separate consumer. Flag required changes to the bundled SDK, bindings, release inventory or generated layouts. Keep edits to another repository and real-device installation outside routine cleanup.

## Verify the change

Use the [test map](ARCHITECTURE.md#test-map) from the repository root. Run focused targets first, then the broader suite where practical. For a fix, cover the failure and the next valid operation. Check both return values and side effects. For timing code use controlled ticks and a fake clock. For ordering code permute inputs.

Keep failure injection in host tests. A successful host build cannot establish pedal timing, target memory fit or platform MIDI behavior. Do not change fixtures or relax checks just to make a runner pass.

Report the path reused, old code removed or retained, commands and outcomes, unverified targets and any compatibility or resource change. Update the architecture guide when ownership or testing changes.
