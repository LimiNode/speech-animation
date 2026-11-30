# Acoustic timing of predicted visemes

Use `OnlinePredictiveVisemePlanner::observe_acoustic_hop` instead of
`observe_samples` when the consumer has the analyzer's fixed sample-clock hops.
Call it once for **every** hop, including leading silence, pauses and the final
partial hop. Supply that same interval's activity and **raw** linear PCM RMS
in [0, 1]. The adaptively normalized `energy` value is not a substitute.
The landmark thresholds are calibrated for 10 ms hops; changing the analysis
hop changes their time resolution. Splitting identical PCM into different
callback sizes does not. The nominal-only API
remains available; mixing modes within an utterance is rejected.

The result is at most one immutable cue for the observed hop. Text determines
which shape is expected. The waveform changes only its timing:

- Silence emits no cue and does not spend pronunciation time. A valley at
  least 20 dB below the recent speech peak for 30 ms also suspends text
  progression, even if the absolute activity gate remains open. The peak
  decays (400 ms half-life), the exit threshold is about 16 dB below the
  reference, and sustained lower-level active speech is reacquired within
  400 ms. This changes only predicted shapes, not PCM or the jaw envelope.
- A pause of at least 100 ms can consume an adjacent separator. At a phrase
  boundary it may also pass one trailing unshaped consonant, never a vowel
  or a bilabial. Text spaces (`sp`, `sil`) and final punctuation cost no
  active samples. Internal punctuation (`pau`, `pause`) can wait up to
  200 ms of active speech for a real break, falling back to the jaw in the
  meantime. A separator never produces Closed on active audio.
- A sustained rise (at least 20 ms and 1.5 times a recent trough) is a possible
  syllable nucleus. A nearby expected vowel can take it; this is not a search
  through the rest of the words. A drop below 55% of the local peak releases
  the nucleus. The previous unit and a matched vowel retain at least half a
  nominal duration; the matched vowel can stretch to twice its nominal duration.
- A missing rise cannot stall the text clock indefinitely: a consonant
  immediately before a vowel waits at most 1.5 nominal durations, rounded to
  a hop. When the sequence is exhausted the planner emits nothing, leaving
  the audio-reactive fallback to finish the utterance.
- Successive nuclei matched to *consecutive* expected vowels estimate the
  speaking rate from observed versus nominal spacing, excluding observed
  pauses. Only plausible rates smooth future duration priors (bounded to
  0.65–2 times nominal). No cue already returned is rescheduled.

These are causal envelope landmarks, not pitch detection, phoneme recognition
or forced alignment. Frication, adjacent vowels without a dip, a missed pause
or incorrect pronunciation can still give the wrong shape. Every returned
cue retains its provider confidence and `PredictedPronunciation` evidence.
The caller need not hold PCM to obtain a prediction.
