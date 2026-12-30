# Poly Pitch on guitar — where to resume

## ZPK v4 listening candidate

Compare **Direct** and **Phase** on the same dry guitar recording. Phase is
opt-in and reuses each FFT peak's complex I/Q values. No separate phase
splitter or extra FFT is required. The slot 62 reference uses the old
Slope Filter ID. Rebuild that part of the patch for ID 17 before trying
the v4 setup. The original slot and package on the device remain v3.

Add `-DPITCHCV_BENCH` to the command in [test/pitchcv.c](../test/pitchcv.c)
to repeat the synthetic comparison. Each mode gets 192 isolated E2 and A2
plucks with six voices, Fast, 75 Hz and positive gates. Across 8,160
updates from about 120 to 800 ms after onset, a hit means any voice is
within 50 cents of the root. A hit can coincide with a false extra gate.

| Detection | Root present | Multiple gates |
| --- | ---: | ---: |
| Direct | 38.03% | 78.53% |
| Phase | 80.13% | 24.80% |

Grouping harmonics accounts for most of the gain. Disabling the extra
phase check improved isolated plucks to 87.9% hits and 15.5% multiple
gates, but made overlapping notes easier to mistake for bass. For example,
with simultaneous 220, 336 and 770 Hz tones, Fast inferred 110 Hz in
385 of 420 sustained frames without the phase check and 35 with it.
At exactly 220, 330 and 770 Hz both variants inferred 110 Hz throughout.
The phase check cannot disambiguate perfectly aligned harmonics.

In the 672 archived synthetic cases, sustained note recall and extra
gate counts matched Direct. Across 48 separate weak bass to chord
transitions, target recall rose from 59.55% to 72.40%. All gates
closed after muting. These results still need a listening test and a
pedal DSP measurement. Preserve the v3 reference for comparison.

## Archived v3 experiments

- **Listening reference** — Local snapshot `out/backup/poly-pitch-best-a32b537d/`, local tag `poly-pitch-best-a32b537d`, CRC32 `a32b537d`. The SD file matched this build at the last readback.
- **Temporary trials** — Selective octave rejection `a17ce9c9` in `out/tests/poly-pitch-trials-a32b537d/`, then open-string recovery `d9437d2e` in `out/tests/poly-pitch-open-d9437d2e/`. The latter was last installed in RAM. Its live performance is unconfirmed. A power cycle restores the SD build. Check the running package and whether the patch was reloaded before attributing a recording to either build.
- **Listening setup** — Slot 62, six voices, Fast, Direct, 75 Hz floor, six positive gates. Keep the envelope follower disconnected from the VCAs for the diagnostic pass. The player reported roughly 70–75% DSP in earlier six-voice sessions. Measure the whole patch again for each candidate.
- **Constraint** — Preserve the SD reference and the live patch. The local trial files under `out/` are outside Git.

## Why a single pluck sounds like a chord

Low E at 82.4 Hz has overtones at 164.8, 247.2 and 329.6 Hz. A guitarist can also play those three pitches together as E3, B3 and E4. A strong peak near 330 Hz alone cannot tell us whether the high E string was struck. The open A string at 110 Hz creates a similar ambiguity at 220, 330 and 440 Hz.

[DAFx research on pickup and plucking position](https://www.dafx.de/paper-archive/2017/papers/DAFx17_paper_43.pdf#page=2) shows how both positions can suppress specific harmonics. Fretting changes the vibrating string length and the relative pickup position. That makes a change in harmonic balance plausible here. A recording is needed to distinguish it from sympathetic vibration, fret noise or input distortion.

The last trial (`d9437d2e`) looks for a common low root at or below 120 Hz. It depends on a few particular harmonics when that root is weak or absent. In synthetic E/A tests, extra gates disappeared for the rich spectra but remained in **25.4% of measured frames** with varied picking and pickup positions. Those tests do not predict performance on this guitar.

## What commercial pedals tell us

| Example | Publicly documented behavior | Useful lesson |
|---|---|---|
| [BOSS SY series](https://articles.boss.info/the-complete-guide-to-guitar-synthesizers/) and [DigiTech Whammy](https://digitech.com/dp/whammy/) | BOSS describes reshaping the guitar waveform. Whammy offers a mode for shifting whole chords. | Chord audio can survive processing without exposing a reliable list of notes. |
| [Source Audio C4 guide, pp. 24–25](https://sourceaudio.net/uploads/1/1/5/1/115104065/sa249_c4_synth_user_guide.pdf#page=24) | The synth offers oscillator sources and separate polyphonic pitch-shift sources. | A patch can give the attack and the sustained synth tone different jobs. |
| [BOSS OC-5](https://www.boss.info/us/whats_new/press_releases/2020/BOSS_Announces_OC-5_Octave_Pedal/) | A range control can restrict octave processing to the lowest note in a chord. | One dependable bass voice could be independently useful. The lowest sounding note can differ from the chord root. |
| [Jam Origin MIDI Guitar](https://www.jamorigin.com/technology/) | The standard tracker converts a conventional pickup signal into independently playable notes. Its hex version receives separate string signals. | The standard tracker is the closer functional comparison for six pitch CVs and gates. |

These are documented capabilities. The proposed algorithms below are our own adaptations. [Repitch](../src/firmware/packages/module/repitch/README.md) uses waveform similarity to splice shifted audio. Its successful splice says little about whether a particular 330 Hz component deserves another oscillator.

## Experiments in recommended order

### 1. Require evidence of a separate attack for an extra gate

In `spectrum_block()` the strum cue is a rise in total spectrum level. In `pick()` and `screen_new()` a strong shared harmonic can then fill a spare voice. A loud low E can supply both the cue and the candidate.

Keep the leading note immediate. For an ambiguous additional pitch, compare energy at that peak and its harmonics with the previous frame and with the changing bass overtones. Favor a rise that the bass cannot explain. Give credit for a new upper partial or a distinct delayed attack. Simultaneous notes can still qualify through independent spectral evidence. Keep the existing legato reassignment and phase-based sustain path. Do not require a fresh attack to continue a gate.

[SuperFlux](https://www.cp.jku.at/research/papers/Boeck_Widmer_DAFx_2013.pdf) compares against nearby frequencies to avoid counting pitch movement as repeated attacks. [Onsets and Frames](https://magenta.tensorflow.org/onsets-frames) separates the evidence for starting and continuing a note in piano transcription. Borrow those ideas using the existing FFT. No neural model or future frames are required for this proposed test.

**Watch for** quiet simultaneous chords losing upper notes. Compare low E alone with the same E followed by a high E at several delays. Preserve hammer-ons and bends.

### 2. Let overlapping notes share spectral energy

The current picker zeroes most peaks assigned to a harmonic family, with exceptions for ringing and shared notes. Try subtracting only the energy the selected note plausibly explains. Score the next candidate on what remains. Stop when another note adds too little independent evidence. Six voices remain available.

[Klapuri's iterative multi-pitch estimator, section 2.4](https://ismir2006.ismir.net/PAPERS/ISMIR06125_Paper.pdf) describes weighted harmonic scoring and partial cancellation. Start with the existing peak shortlist and a bounded number of passes. Compare weighting alone and cancellation separately. Residual overtones can still open false gates if too little is subtracted.

### 3. Learn the guitar's low-string sound

Use a few isolated open E and A plucks to estimate typical relative harmonic levels at attack and during decay. Compare those profiles with the competing high-note explanation only when ambiguous. Include a fretted A on the low E string as a same-pitch control. Keep one pickup position for calibration and reserve a second take for testing.

[Hartquist](https://digitalcommons.calpoly.edu/theses/808/) adapted a note library to the input guitar. [Ragnarsson](https://ltu.diva-portal.org/smash/get/diva2%3A1118185/FULLTEXT01.pdf#page=2) encountered a latency problem in a real-time guitar transcription implementation. Test a small profile lookup first. A full matrix factorization port would need separate timing evidence.

### 4. Try a different musical target in a separate patch

For immediate chord response, try a filtered guitar or Repitch layer carrying the entire strum, plus one bass oscillator or two to four high-confidence synth voices. Reduce oscillator and VCA count before adding Repitch and measure DSP. Listen for a doubled attack and unwanted bass notes over inversions. This option trades away independent control of some chord tones. Keep it separate from the six-CV experiment.

## A repeatable listening test

Capture two short, dry, unclipped mono takes, ideally at 48 kHz. Use the same pickup and input gain. Mute unused strings on the first pass, then play naturally. Leave silence between groups.

1. Play open E and A softly and firmly. Compare open A with the fifth fret on low E. Repeat with the other strings damped.
2. Play low E alone, then add open high E after a short delay. Play the E3–B3–E4 voicing alone and then with low E. Include a high A voicing without open A.
3. Strum up and down, let the treble strings decay, then mute abruptly. Finish with a hammer-on, pull-off, slide and bend.

Replay the same samples through [the native test harness](../test/pitchcv.c) using a new WAV input adapter. Log all six pitch/gate pairs together every 64-sample audio block. The two archived MIDI traces revisit gate 1 every **189.1 and 187.9 ms** at the median, with about 15 ms between reading a gate and its pitch. Fast updates every **16 ms**. Those traces show broad trends but can miss short gates and cannot establish onset latency.

Count false high gates per isolated pluck, their duration, missed intentional high notes, attack-to-correct-gate time, octave changes during decay, and time to silence after muting. Match notes across all jacks before counting errors. Check the pedal DSP separately.

**Proposed decision rule** — Prefer fewer audible false gates on both takes with no loss of intentional chord notes or legato continuity. Flag any median onset or release regression greater than one Fast hop. If a variant wins only on synthetic plucks, keep the saved reference.
