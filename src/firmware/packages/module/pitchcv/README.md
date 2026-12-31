# Poly Pitch

Experimental pitch detector with one audio input and up to six pitch CVs with optional per-voice gates.

## Try it

Poly Pitch uses function ID 193 (patch type 449).

Copy `pitchcv.zpk` from `extras/` to `/ZOIB/` on a card with the matching
ZBase. In the ZoiB picker, choose **Load modules from SD**, then insert
**Poly Pitch**. The stock Pitch Detector and patches using it are unchanged.

For a temporary update with Monitor connected over MIDI, run
`zoib install out/extras/pitchcv.zpk` from the repository root. An existing
instance keeps its old code. Insert a fresh instance or reload a saved
patch to use the update. MIDI installation lasts until reboot. A patch
saved with gate cables needs the updated package on the card at boot.

Connect a clean signal to **audio in**. Connect **pitch 1** to an oscillator
at 100% strength with the oscillator frequency turned all the way down.
The pitch CV is continuous, with 0.1 per octave and 0.4 at 440 Hz. Use a
quantizer downstream if you want stepped notes.

Start with one voice and set **lowest freq** just below the lowest note
you play. Try two voices for double stops. Each additional voice adds one
output block. Leave enough free grid space when increasing polyphony.

| Source | Lowest note | Suggested setting |
| --- | --- | --- |
| Five-string bass | B0, 30.87 Hz | 27.5 Hz |
| Four-string bass | E1, 41.20 Hz | 40 Hz |
| Drop D guitar | D2, 73.42 Hz | 55 Hz |
| Standard guitar | E2, 82.41 Hz | 75 Hz |

## Detection

**Auto** is the default for new modules. It uses **Fundamental** for one
voice and **Phase** for two to six voices. Changing polyphony in Auto
switches detection as needed. Existing patches keep their saved mode.
Select Auto and save the patch to follow the voice count.

**Fundamental** can infer a missing bass note from matching
harmonics. Use it when a weak fundamental makes a single string sound
an octave too high. Patches saved before the detection option use Fundamental.

**Direct** favors measured pitches. Try it when a high guitar chord
collapses into a single low note. It skips missing-root inference and
prevents weak low peaks from using stronger overtones to qualify for a
voice. It still groups harmonics of clear notes. If the fundamental
is missing, a single string can sound as one or more higher pitches.

**Phase** is experimental. Try six voices, Fast and a 75 Hz floor if
one plucked low E or A opens several gates in Direct. Phase compares the
rotation of the real and imaginary parts of individual FFT peaks between
updates. It can recover a weak bass note up to 120 Hz from its overtones.
If a strong upper peak moves independently, Phase rejects that bass
guess to protect the chord. It needs no separate I/Q module, extra
input or additional FFT. It uses Direct rules for a single voice.

A ringing chord or a strong unrelated peak can block recovery. Closely
related chord tones can still merge, and a sparse pluck may still sound
like several notes. Compare Direct on the same passage.

Changing the active algorithm restarts tracking and briefly closes the gates.
All detection settings use the same pitch and gate jacks.

## Resolution

Choose **Fast** (default) for guitar chords. Try **Precise** for bass
or close intervals if the extra delay is acceptable. With two to six
voices, changing polyphony keeps the same analysis timing.

| Resolution | Analysis window at 6 kHz | Update interval |
| --- | --- | --- |
| Fast | 512 samples (85 ms) | 16 ms |
| Precise | 1024 samples (171 ms) | 32 ms |

Fast keeps the original adaptive 128 to 1024 sample window in mono.
Precise uses 1024 samples at every voice count. Changing resolution
restarts tracking, so gates close briefly. Older patches with the
previously unused resolution byte at zero select Fast on reload.

## Gate outputs

Leave **gate outputs** off to keep the original grid layout. Set it to the
voice count for a gate per pitch. Gate blocks follow all the pitches, so
four voices with four gates occupy nine cells including the audio input.
Extra gates stay inactive. Each gated pitch holds its last value after
release. Pitches without gates return to zero, which is also A0.

- **Gate** sends 1 while the voice is active and 0 otherwise. Connect to an
  ADSR gate or directly to a VCA level at 100% strength with its knob at
  minimum. Disconnect the envelope follower from that VCA to hear just
  the gate. The gate gives full level even on quiet notes.
- **Mute** sends 0 while active and −1 otherwise. For a shared envelope
  follower, leave its connections to each VCA level in place. Connect each
  mute output to its matching VCA level at 100%. With the level knobs at
  minimum the negative CV cancels the follower for idle voices.

## Tracking and limitations

New pitches normally need two agreeing frames. In polyphonic mode a
sharp rise in level starts a 128 ms window for chord detection. After
removing harmonics, the detector looks for two new pitches below 800 Hz.
If a voice is already playing, it needs at least three candidates to
distinguish a strum from a legato transition.

During a recognized strum, quieter strings below 800 Hz can join the
chord in two or three frames. Independent notes get first choice of
voices. A strong peak that also fits a lower string's second, third or
fourth harmonic can take a spare voice. This helps with octave voicings
but can also admit overtones or incidental string hits.

Once three or more pitches establish a chord, a later bass string is
less likely to displace a ringing treble note. Notes that join later
also get sustain protection in either mode, including above 800 Hz,
once they track independently alongside another voice for about 64 ms.
If a chord voice loses
its peak, the detector compares the waveform in its frequency band with
the previous frame. It checks whether the phase advanced as expected
for that pitch, allowing for some decay. A close match keeps the gate
open and holds the last pitch. This check uses the existing FFT and
cannot start a new voice.

The match requires energy above the spectral floor and at least 1/64
of the strongest peak. A nearby note or a shared overtone can still
prolong a gate. When the match fails but enough energy remains at the
pitch, the detector can bridge another 48 ms in Fast or 32 ms in
Precise. Silence still releases the gates normally.

Outside the strum, adding a voice while another rings takes three
frames, or four in Fast without overtone support. Quiet additions need
steadier tuning. Rapidly fading isolated peaks have to qualify again.
A pair near a perfect fifth can take one extra frame to distinguish
two notes from the second and third harmonics of one string.

In polyphonic mode, new notes at 550 Hz and above (800 Hz during a
recognized strum) get an extra check for their own overtones.
Without that evidence, a peak must reach a third
of the strongest peak and stay in tune for four frames at a 16 ms hop
or three frames at a 32 ms hop. When two high peaks form a perfect fifth,
only the ones with overtone support can open new gates. Soft high notes
and clean high fifths can be missed. Established notes keep tracking.

During a legato change, a single replacement note normally reuses the
same gate. When a polyphonic voice appears to jump up an octave, the
detector holds the previous pitch while checking for a sustained change.
This takes four agreeing frames at the 16 ms hop or three at 32 ms.
Brief octave jumps can be skipped, including intentional ones.

After a chord note has settled for about 64 ms, a quieter octave can
become prominent as other strings fade. Outside a recognized strum the
detector checks for a rise in that octave's own level before letting it
take over a voice. It also watches for the same fading tone after the
old gate closes. Octaves already sounding on separate voices keep
tracking. A soft reattack against a ringing octave may be missed.

The detector bridges short dropouts and smooths small pitch changes.
Sustained notes keep their outputs as their relative levels change.
Output numbers do not identify strings or sort notes by pitch. Gates
indicate activity and can stay high across a legato pitch change.

The detector searches for fundamentals up to 1.5 kHz. In Fundamental
mode it can infer a missing root from three or more matching harmonics. Strong
unrelated peaks in a chord favor directly measured notes instead.
As a string decays, the detector follows partials through the 18th within its search
range. A high partial needs a stronger attack to break away from the
ringing note in polyphonic mode. This helps suppress false high
notes but can merge an intentional octave or miss a soft octave change.
Close intervals, distortion and loud fret noise can still cause mistakes.
The lowest frequency setting limits the search. An overtone of a note
below the limit can still register.

Fewer voices limit the number of peaks and searches. Each instance
reserves about 30 KiB of SDRAM at every setting.

In a native test with six voices and a 75 Hz floor, a synthetic low E
with a stronger second harmonic opened its gate at 77 ms in Fast and
155 ms in Precise. A separate six-tone test opened all six gates at
96 ms and 160 ms respectively. Actual attack time depends on the signal
and where it starts in the analysis cycle.

The native regression test and build command are in `test/pitchcv.c`.
