# Pitch transposition in standard E

The original delay-based pitch shifter was effective for lowering isolated notes on the two
lowest strings in this test. The results do not support using it for general
polyphonic guitar transposition.

## Measurement

At 48 kHz, the inputs were sustained sine waves at the six open-string
fundamentals (82.41, 110.00, 146.83, 196.00, 246.94 and 329.63 Hz), tested
individually and summed at equal amplitude. The NAMplified processor ran at
128 samples per block. Rubber Band LiveShifter ran separately in mono with
the short window and its native 512-sample block size.

The figures show the share of output power at the expected frequencies,
calculated as input frequency times 2^(semitones / 12). The analysis discarded
the first second and used a Hann window over the following two seconds.

| Input | Semitones | Original shifter | Rubber Band |
| --- | ---: | ---: | ---: |
| Low E | −2 | 100% | 100% |
| High E | −2 | 0.06% | 100% |
| Six open strings | −2 | 24% | 40% |
| Six open strings | −5 | 3% | 25% |

The original pitch regression test passed. It covered bypass and two isolated
octave shifts. Rubber Band reported 47 ms of internal start delay at −2
semitones. The NAMplified integration adds one 512-sample block (about
11 ms at 48 kHz) for adapting the shifter to host block sizes.

For a live transpose comparison, use the same dry guitar DI for each candidate.
Include palm-muted low notes, power chords and open chords at −1 and −2
semitones. Measure the onset delay and audition the shifted recordings for
attack, pitch stability and artifacts.

## Causal filter-bank prototype

[`LiveTransposeProbe.cpp`](../Tests/LiveTransposeProbe.cpp) tests a mono
harmonic resynthesis experiment outside the plugin. It tracks phase in
72 chromatically spaced bands. The adaptive variant briefly uses a faster
analysis after an onset and returns to a slower rate for sustained notes.

```sh
clang++ -O3 -std=c++20 Tests/LiveTransposeProbe.cpp -o /tmp/live-transpose-probe
/tmp/live-transpose-probe
```

To include the Rubber Band baseline, build with
`-DNAM_TRANSPOSE_COMPARE_RUBBERBAND`, the Rubber Band header include path,
and the same library used by the plugin. On macOS that library also links
Accelerate. Clip mode takes `-1` or `-2`, then `adaptive` or
`rubber-band`, followed by input and output paths for 48 kHz mono
little-endian float32 PCM.

At −2 semitones, the adaptive 10 ms configuration produced about 91% of
sustained output power at the expected frequencies for both the synthetic
power chord and the synthetic E-major chord with harmonics. Its onset was
detected about 3 ms after the input on those tests. The 12 ms version
reached about 99% on both chords. The synthetic onset metric is a threshold
crossing and does not measure steady-state alignment.

On the [Pedal Sim CC0 clips](https://github.com/RPHeidrick/pedal-sim/blob/main/samples/README.md),
assembled from real FreePats DI note recordings, RMS-envelope correlation
estimated 7 ms (power chords) and 6 ms (open chords) for the adaptive
10 ms configuration at −2 semitones. The 12 ms configuration gave 15 ms
and 21 ms, respectively. Rubber Band measured 58 ms on both clips by the
same method. Correlation was weak, especially on the open chords, so these
are rough envelope delays. The recordings do not establish subjective
quality or DAW latency.

## Live downshift in V2

The signal path centers the configured guitar input before pitch processing.
Input trim, pre-effects, NAM amps, cabinet processing and post-effects follow
the shifter. The −1 and −2 semitone settings use Signalsmith time compression
followed by interpolation at the exact pitch ratio. The spectral window is
1,664 samples and its hop is 416 samples at 48 kHz. Direct spectral bin mapping
was rejected after it detuned a steady note. Shorter time-compression windows
separated attacks well but weakened chord and interval spectra. The 1,664-sample
window preserved those spectra better. Rubber Band still handles other shifted
intervals. Zero semitones bypasses the shifter. The existing `pitchSemitones`
parameter retains its ID, version, range, and step size.

### Release measurements at 48 kHz

Apple Silicon, arm64 Release with `-O3`, same machine and fixed input files.
Callback figures are medians across the six guitar fixtures. They include the
bypassed rig and output stage. Amp rendering is excluded from the callback
timings.

| Shift | Host delay before | Host delay after | Mean at 64 samples, before → after | Mean at 128 samples, before → after |
| --- | ---: | ---: | ---: | ---: |
| −1 | 2,686 samples / 55.96 ms | 1,717 samples / 35.77 ms | 30.64 → 9.36 µs | 59.78 → 17.47 µs |
| −2 | 2,783 samples / 57.98 ms | 1,769 samples / 36.85 ms | 30.83 → 8.74 µs | 59.80 → 14.95 µs |

The synthetic burst check found 1,664 and 1,792 samples by envelope
correlation with 32-sample resolution. The automated latency check repeats
the comparison at 64 and 128 samples per callback and requires agreement
within 64 samples. A spectral window can still spread or move individual
attacks within that alignment.

On the edited low-note fixture, the gap RMS relative to the note RMS went
from −49 to −68 dB at −1 and from −47 to −66 dB at −2. Through the fixed
high-gain NAM rig, the gaps went from −8.3 to −15.4 dB at −1 and from −8.1
to −12.1 dB at −2. Open-chord envelopes
tracked the source better, but the −2 shifted-spectrum score fell from 0.987
to 0.951. The edited two-note fixture showed a smaller spectrum change
(0.993 to 0.979 at −2). The edited bend retained the expected frequency
content but showed weaker envelope correlation. Listen for changes in
attack shape and sustain on bends, and for less stable voicing on full
chords. These are measurements from the fixtures. The live feel remains a
hands-on listening check.

### Reproduce the listening pairs

Use mono 48 kHz DI fixtures or use the probe's resampler for a source at a
different rate. The same fixture files and the same factory
`JP2CP_Boosted_AmpCab.nam` are used for the original and new rendering.
Open, power and single-note clips are CC0 recordings assembled by Pedal Sim
from real FreePats guitar samples. Low-note staccato, two-note intervals and
bends are edited from those recorded notes. The staccato fixture approximates
a palm mute, and the bends are simulated by varying the note's playback rate.
The latency burst is a synthetic sinusoid. No QC or Axe-Fx reference was
available. [Pedal Sim sources and license](https://github.com/RPHeidrick/pedal-sim/tree/2d02c94d7c13bdfe3124296c6cac717aacb7d0ea/samples)

```sh
export CFFIXED_USER_HOME="$PWD/build/test-home"
export NAM_PITCH_DI=/path/to/di
export NAM_PITCH_RESULTS=/path/to/render-directory
export NAM_PITCH_AMP="$PWD/Assets/Factory/NAM/JP2CP_Boosted_AmpCab.nam"
build/NAMplifiedTests pitch_render "$CFFIXED_USER_HOME" > "$NAM_PITCH_RESULTS/metrics.csv"
python3 Tests/PitchBlindPack.py /path/to/before /path/to/after /path/to/Blind-AB
```

For the baseline, use the renderer with the processor from commit
`eefd9fe`. The probe keeps the always-on output limiter below its active
range and compensates its fixed gain. It checks that bypass renders at unity
before feeding the isolated pitch output to the amp. The blind pack trims
reported latency and matches the whole-clip RMS separately for pitch and amp
renders. Keep the separate answer key closed until after listening.
