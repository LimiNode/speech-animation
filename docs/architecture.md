# Architecture notes

The core has one clock: `(utterance_id, sample_begin, sample_count,
sample_rate)` from PCM. It never observes callback arrival time. `feed()`
requires contiguous sample positions, so a reordered callback is rejected
instead of silently changing animation timing. An adapter can queue and reorder
chunks before calling the analyzer if its transport permits reordering.

The v0 path is deliberately causal:

```text
PCM sample → one-pole energy envelope → adaptive normalization
           → silence/activity + mouth opening
```

There is no look-ahead buffer and no background thread. State is owned by one
`SpeechAnimationAnalyzer` instance, and `reset()` is the explicit
cross-utterance boundary. DSP state evolves per sample, then public spans are
summarized on a fixed hop anchored to the first accepted sample position. A
complete run is therefore invariant under one large chunk, fixed-size chunks,
irregular chunks, and one-sample chunks; hop boundaries never move with input
chunk boundaries.

Activity is checked against the original PCM level before adaptive gain.
A causal 3 ms power average opens the gate above `activity_floor_rms`
(default 0.002 of full scale, about -54 dBFS) and closes it at or below half that
level. While closed, normalized energy and mouth opening are zero. The short
detector is independent of the animation release, so a loud word cannot hold
the mouth open throughout a long pause. A transition inside a hop contributes
only to that hop's summary; no audio is withheld. Above the gate the normal
gain and mouth smoothing still apply.

`raw_rms` always reports the linear RMS of the sanitized samples in that
exact hop, including below the gate and in the final partial hop. It carries
level evidence for timing hints, not phoneme identity.

This is a level gate, not a speech classifier: speech below the configured
floor can be missed and sufficiently loud noise can pass. Calibrate the floor
for atypical input gain, or set it to zero to retain relative-only detection.

`SpeechAnimationSpan::viseme` is empty in v0. Energy and mouth opening carry
`AudioReactive` semantics and must not be presented as a known phoneme. A
future pronunciation provider may add `PredictedPronunciation` spans, while a
later aligner may refine only future spans to `AcousticAligned`; already played
sample ranges remain immutable at the presentation layer.

The opt-in `speech_animation::experimental` target contains a research-only
audio-reactive shape estimator. Its amplitude and spectral variants emit a
separate cue type with soft A/E/I/O/U weights and retain `AudioReactive`
evidence. Their analysis frame ends at the cue's own sample range (with a
shortened warm-up frame), so they never attribute future samples to an earlier
cue. They do not alter the production analyzer or claim phoneme recognition. See
`docs/spectral_research.md` for the reproducible A/B/C experiment and its
current limitations.

The fixed-hop public representation is the production-facing v0 shape. The
benchmark compares 1-sample, 80-sample, 10 ms, 40 ms, and 80 ms input chunks;
all produce the same sample-addressed hop timeline. A future adapter may choose
a different hop, but it must remain anchored to the canonical sample clock.
`flush()` is the terminal boundary for the current utterance: it emits one
final partial hop when needed, then becomes idempotent. A subsequent `feed()`
is rejected until `reset()`, so an intermediate flush cannot shift the hop
grid.

The predictive-viseme contract now lives in `predictive.hpp`: a pronunciation
provider supplies an ordered viseme sequence and relative duration weights,
then `PredictiveVisemePlanner` allocates contiguous sample-addressed cues and
can annotate analyzer spans by overlap. It deliberately does not parse text,
infer phonemes, add look-ahead, or include Qwen, PocketTTS, xVibe, Unity, Godot,
VRM, or Live2D headers. Acoustic alignment remains a later evidence upgrade.

The optional application integration layer in `integration/` maps neutral
`SpeechTimingChunk` values into `PcmChunk`, drains them through a bounded
non-blocking queue, and emits JSON-serializable receipts. It is deliberately
outside the core target so a TTS bridge can depend on it without making the
analyzer depend on that bridge. Completion and cancellation append a synthetic
fade receipt at the next sample position and mark exactly one terminal receipt;
no synthetic PCM is inserted into the playback timeline.

## Predictive pronunciation boundary

`core/include/speech_animation/predictive.hpp` defines the backend-neutral
boundary for the next milestone. A pronunciation provider emits
`PronunciationUnit` symbols and confidence; `PronunciationVisemeMapper` maps
those symbols to the small semantic `Viseme` taxonomy. The mapper is
conservative: unsupported symbols become low-confidence `Neutral`, and no
audio amplitude is treated as phoneme evidence.

`speech_animation/spelling.hpp` offers `pronunciation_from_spelling()` for
applications without a phoneme provider. It is the shared low-confidence
English/Russian approximation used by both live and recorded-input examples:
ASCII and Cyrillic case folding, a few English letter pairs, approximate
Cyrillic mouth shapes, and collapsed word/phrase separators. It ignores
unsupported characters and Cyrillic hard/soft signs; it is not G2P.
The default 4096-unit bound returns no sequence on overflow, preserving the
audio-reactive fallback instead of a misleading partial phrase.

ASCII normalization changes only `A`-`Z`; all other bytes, including UTF-8,
are preserved byte-for-byte. An empty pronunciation symbol is unknown rather
than silence. Explicit pause markers map to low-confidence `Closed`, while
Cyrillic spelling-level approximations use reduced confidence where context
can change the underlying phonetics; `й` is a low-confidence `Neutral` glide.

`PredictiveVisemePlanner` then consumes the resulting
`PredictedVisemeSpec` sequence together with a `SpeechContext` containing the
known PCM duration. It emits contiguous `PredictedVisemeCue` records on the
canonical sample clock, with `PredictedPronunciation` evidence. The output is
deterministic for a given pronunciation sequence and duration, independent of
callback timing or input chunking.

This planner requires the full duration. For unknown duration use the online
planner below. Neither planner performs forced alignment. A presentation consumer must treat these cues as
tentative and fall back to the audio-reactive signal when no reliable
prediction is available.

## Online planner policy

`OnlinePredictiveVisemePlanner` adds the streaming placement stage without
changing the full-duration planner or playback selector. It is a stateful,
consumer-side component with `begin()`, `observe_samples()`, `complete()`,
`cancel()`, and `reset()` lifecycle methods. It receives sample ranges rather
than PCM buffers and never reads callback arrival time. Every mutating event
also carries the `utterance_id` supplied to `begin()`, so delayed callbacks
from an older generation are rejected even when their sample offsets happen
to match a new utterance. Request/epoch ownership remains the integration
layer's responsibility; this ID fence is the core's local guard. `reset()` is
owner-controlled lifecycle state rather than an event accepted from an audio
callback, so delayed callbacks must never reset the planner. Adapters must
provide a unique ID for each generation and must not recycle an old ID while
callbacks from that generation can still be in flight.

The caller supplies an explicit `samples_per_weight` hint. This is a nominal
provisional timing policy, not an acoustic duration claim; a zero hint is
rejected. Nominal intervals are calculated once at `begin()`, while
`observe_samples()` advances an observed PCM frontier and publishes only full
intervals that are now observed. A partial current interval is held until
completion, where it may be emitted clipped to the observed frontier. No
published interval is ever retimed, duplicated, or emitted beyond observed
PCM. If pronunciation ends before audio, the remainder is uncovered for
audio-reactive fallback; if audio ends first, future pronunciation units are
dropped rather than stretched into nonexistent samples.

Alternatively feed fixed analyzer hops to `observe_acoustic_hop()` to use
activity, real pauses and changes in RMS to guide the placement of expected
vowels. Do not mix modes in one utterance; see [acoustic timing](predictive_acoustics.md).
Both modes retain `PredictedPronunciation` evidence and perform no G2P,
forced alignment, blocking, or background work.
