# Wide Lead

Open **Artist → Sedosa → Wide Lead**. The factory JP2CP amp/cab capture feeds
**Stereo Lead** delay and then **Studio Plate**. The lead sound uses a dotted-eighth
ping-pong delay, 38% feedback, 26% delay mix, 150 ms ducking release, and a plate with
26 ms pre-delay and 19% mix.

Stereo Lead keeps the first echo clear and filters each recirculation. Ducking
attenuates the wet output while the guitar is active. The feedback continues
behind the phrase, so an echo already in flight can emerge in the pause.
Time changes crossfade two taps over 25 ms. Fast automation can briefly
overlap two echo timings. The existing Analog mode with its pitch glide is
available through the classic engine.

Studio Plate builds density with input diffusion and an eight-line modulated
feedback network. Its bass and treble decay faster than the midrange. The
pre-delay keeps the attack out of the initial wash. Width trades stereo
spread for a more centered wet signal. Both new effects stop accepting input
when bypassed and let their existing tails decay. Existing parameter IDs,
automation values and the default classic algorithms are preserved. Old
sessions are restored with the classic engine choices.

## Reaper listening check

1. Set a 48 kHz project to 120 BPM. Insert NAMplified VST3, load **Wide Lead**,
   and select a stereo track output. Play a fast line, hold a bend, then stop
   sharply and leave space for the echoes. At 150 BPM, each dotted eighth
   moves from 375 ms to 300 ms.
2. Import each A/B pair onto two tracks at the same start point, with no time
   stretching or normalization. Leave both tracks at unity and switch
   exclusive solo. First compare the delay and plate separately, then both.
   Around 3.05 s, check whether the held bend gains space without obvious
   pitch wobble. After 7.2 s, listen for individual echoes and plate decay.
   Play the mono pair to check the fold-down. Open the separate key afterward.
3. The lead exercise uses real guitar notes assembled into a controlled phrase,
   with a synthesized bend contour. The additional Played DI pairs use a
   continuous guitar recording. The comparison uses the same amp/cab and the
   same source for both engines, and matches the RMS of each entire take.

Audio sources include [FreePats clean electric guitar](https://freepats.zenvoid.org/ElectricGuitar/clean-electric-guitar.html)
and [GuitarJam by Julian-br](https://huggingface.co/datasets/Julian-br/GuitarJam)
(CC0, row 2, revision `2d467bfec90af19301b01123494f4b2ba64c5a3a`).
No matched Axe-Fx recording was available. The A/B uses NAMplified's classic
effects as the audible reference.

## Render measurements

Release processor callback timings on Apple Silicon, including the factory
NAM amp/cab and both effects. Times in microseconds per block, with no
audio-device or DAW overhead.

| kHz | Samples | Classic mean | New mean | Classic p99 | New p99 |
|---:|---:|---:|---:|---:|---:|
| 44.1 | 64 | 84.9 | 84.5 | 98.4 | 99.9 |
| 44.1 | 128 | 157.7 | 157.1 | 176.3 | 192.9 |
| 48 | 64 | 85.7 | 84.5 | 99.3 | 100.3 |
| 48 | 128 | 158.6 | 157.1 | 178.5 | 183.3 |

The 48 kHz impulse shows the left and right repeats at about 375 and
750 ms after the impulse. The new first repeat measured 0.043 peak amplitude
versus 0.013 for Classic before A/B level matching. The second repeat
measured 0.0064 versus 0.0032. The first echo stands farther forward even
though the recirculations fall away faster relative to it.

At the Wide Lead setting, the last 10 ms plate window above −40 dB relative
to its strongest wet window occurs at about 1.13 s, versus 2.38 s for Classic
under the same control settings. Stereo correlation over the first wet second
drops from 0.30 to 0.09. The mono fold-down costs about 2.6 dB of wet energy
relative to the average stereo-channel energy. The shorter default tail
leaves more room for successive notes, with a trade-off in perceived sustain
on sparse solo lines. Increase **Size** for a longer wash.

The new DSP allocates its delay buffers in prepare. Its processing paths
use preallocated buffers and contain no locks. The format matrix measures
the shared JUCE processor. For real-device buffer behavior and headphone
tone, use the Reaper check above.
