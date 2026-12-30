# Changelog

## Unreleased

- Recorded detaches the old output before invoking reset callbacks and
  warns when a busy source prevents Inspector startup. Accepted playback
  is one-shot. Both players leave the replacement pose alone on source loss.
- Added playback ownership, pause, PCM page-wrap and underrun regressions.

- Explicit Recorded commands supersede Inspector startup. Rejected replacements
  preserve playback. Both players release their output once and leave idle
  audio sources alone. Disabling animation also suppresses the output viseme.
- Streaming rejects PCM after the terminal marker. PCM pages and cue storage
  grow on demand on the producer thread, without reusing request handles.

## 0.1.0-preview.1

Local preview of sample-clock recorded and streaming playback. The core runtime has no TTS backend or avatar dependency.
