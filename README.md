# speech-animation

Engine-agnostic, sample-addressed realtime speech animation cues.

The v0 analyzer is a deterministic causal PCM baseline. It exposes normalized
energy, mouth opening, and speech activity. DSP is updated per sample, while
public spans are emitted on a fixed sample-clock hop (10 ms by default). It
does not import or know about Qwen, PocketTTS, xVibe, Unity, Godot, VRM, or
Live2D.

## Unity 6

The [Unity Package Manager adapter](adapters/unity/com.liminode.speech-animation/README.md)
plays recorded clips and live streams against the audio sample cursor. In
**Package Manager → Install package from git URL**, replace `<commit>` with
the full SHA of a revision containing the package:

```text
https://github.com/LimiNode/speech-animation.git?path=/adapters/unity/com.liminode.speech-animation#<commit>
```

Import **Recorded Playback** for a generated tone and a mouth-open indicator.
To animate an avatar, supply an AudioClip with its matching schema v1 receipt
or a stream of PCM and cues. A WAV alone does not produce visemes. Implement
`ISpeechMouthOutput` or use the optional **VRM 0.x** adapter (UniVRM 0.131.4).
The base package needs neither a TTS engine nor a native build.
For Inspector playback, disable **Play On Awake** and **Loop**. When
switching between recorded and live speech on the same avatar, cancel
the current player first. See the [package guide](adapters/unity/com.liminode.speech-animation/README.md)
for source ownership, pause limitations and Unity Test Runner setup.
The CMake CI jobs below exercise the C++ code only.

## v0 usage

```cpp
#include <speech_animation/speech_animation.hpp>

speech_animation::SpeechAnimationAnalyzer analyzer;
speech_animation::PcmChunk chunk{42, 0, 48000, pcm, pcm_count};
auto spans = analyzer.feed(chunk); // complete 10 ms hops
auto final_spans = analyzer.flush(); // optional final partial hop
```

Each returned span is addressed by the canonical PCM sample position. Feed
chunks must be contiguous and ordered by `sample_begin`; a delayed callback does
not affect the result, while an out-of-order chunk is rejected. Hop boundaries
are anchored to the first accepted sample position and then advance by the
configured sample count, never by input chunk boundaries. Call `reset()` between
utterances. `flush()` terminates the current utterance, emits at most one final
partial hop, and is idempotent; calling `feed()` afterward requires `reset()`.

Set `AnalyzerConfig::output_hop_samples` for an exact hop, or use
`output_hop_ms` (rounded once after the sample rate is known). When exact sample
count is set, `output_hop_ms` is ignored and may be zero. The internal DSP
remains causal and has no look-ahead.

Input is normalized floating-point PCM. Finite values outside `[-1, 1]` are
clipped, and non-finite samples are treated as silence. This sanitization is
intentional so that one malformed realtime sample does not abort an utterance.

The optional `viseme` field is intentionally empty in v0: amplitude alone is
audio-reactive evidence, not a phoneme claim. Predictive pronunciation and
acoustic-alignment providers can be layered on later without changing the PCM
clock or importing a backend into core.

## Predictive pronunciation contract

`SpeechContext` and `PredictiveVisemePlanner` provide the first predictive
viseme seam without pretending to be a phoneme recognizer. An application or
pronunciation provider supplies an ordered `PredictedVisemeSpec` sequence;
the planner validates it, allocates positive duration weights over the known
utterance sample count, and returns contiguous sample-addressed cues. These
cues are marked `PredictedPronunciation`; PCM remains the causal timing
evidence and no look-ahead or forced aligner is introduced.

For the first pronunciation vertical slice, an application-owned provider can
convert neutral `PronunciationUnit` symbols with
`PronunciationVisemeMapper::map_sequence()` before passing the resulting specs
to the planner. Unsupported symbols intentionally become low-confidence
`Neutral` estimates, so a presentation layer can fall back to the
audio-reactive mouth signal. An empty symbol is also treated as unknown;
silence must be represented explicitly (`sil`, `sp`, or `pau`) and maps to a
low-confidence `Closed` estimate. Cyrillic letter mappings are spelling-level
approximations, with reduced confidence for context-dependent letters and
`й` represented as low-confidence `Neutral`. This mapper is not a TTS, G2P,
or forced-aligner implementation; backend-specific prepared-text conversion
remains outside the core.

To run the chunk-sensitivity benchmark:

```powershell
cmake -S . -B build -DSPEECH_ANIMATION_BUILD_BENCHMARKS=ON
cmake --build build --config Release --target speech_animation_benchmark
build\speech_animation_benchmark.exe
```

The optional `speech_animation::integration` target provides a bridge-neutral
vertical slice. Push owned `SpeechTimingChunk` values into its preallocated
bounded queue, call `process_available()` from a consumer thread, and serialize
the returned `SpeechAnimationReceipt` values with `to_json()`. `complete()` and
`cancel()` drain accepted PCM, then emit one explicit terminal-fade receipt
anchored at the next sample position; no synthetic PCM is inserted into the
playback timeline. Call `begin()` when a request may terminate before its first
PCM chunk; late chunks are rejected.

`PlaybackLockedCueSelector` consumes those sample-addressed receipts using a
sink-provided `PlaybackCursorSnapshot`. It scopes every selection by playback
epoch and request ID, treats unavailable or stale cursors as neutral, and
exposes terminal-fade progress without adding samples to the audio timeline.

## Online predictive placement

`OnlinePredictiveVisemePlanner` is the streaming counterpart to
`PredictiveVisemePlanner`. It accepts an ordered `PredictedVisemeSpec` sequence
without a final utterance duration. Choose one input mode per utterance. With
sample ranges only, placement uses nominal durations:

```cpp
speech_animation::OnlinePredictiveVisemePolicy policy{120};
speech_animation::OnlinePredictiveVisemePlanner planner(policy);
planner.begin(request_id, sample_rate, first_sample, sequence);
auto cues = planner.observe_samples(request_id, first_sample, sample_count);
auto tail = planner.complete(request_id);
```

The timing hint is explicit `samples_per_weight`; a zero hint is rejected
rather than silently inventing a duration. A cue is published only after its
full nominal interval is observed. `complete()` may publish one clipped cue
for the currently observed partial interval, never beyond observed PCM. Once
published, a cue is immutable; later sample chunks cannot retime or replace
it. Samples beyond the pronunciation sequence remain uncovered so a consumer
can use the audio-reactive fallback. Cancellation publishes no further cues,
and `reset()` is required before another utterance. `reset()` is an
owner-controlled lifecycle operation; delayed audio callbacks must not call it
on behalf of an older generation and must use the matching `utterance_id`
when submitting events instead.

For live speech with analyzer output, submit each fixed hop to
`planner.observe_acoustic_hop(request_id, span.sample_begin, span.sample_count,
span.activity, span.raw_rms)` instead of `observe_samples`. Leading silence
and pauses do not spend the pronunciation sequence; local rises and troughs
adjust expected vowel timing. The optional result is still a prediction.
See [acoustic timing and limitations](docs/predictive_acoustics.md).
