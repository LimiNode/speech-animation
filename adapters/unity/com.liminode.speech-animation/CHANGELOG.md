# Changelog

## Unreleased

- Explicit Recorded commands supersede Inspector startup. Rejected replacements
  preserve playback. Both players release their output once and leave idle
  audio sources alone. Disabling animation also suppresses the output viseme.
- Streaming rejects PCM after the terminal marker. PCM pages and cue storage
  grow on demand on the producer thread, without reusing request handles.

## 0.1.0-preview.1

Local preview of sample-clock recorded and streaming playback. The core runtime has no TTS backend or avatar dependency.
