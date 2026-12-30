# LimiNode Speech Animation for Unity

Local UPM preview. Targets Unity 6; the development editor is 6000.6.7f1.
Install from disk by selecting this directory's `package.json`, or add a
`file:` dependency on the directory in the consumer's Packages/manifest.json.
Relative package paths start at the consumer's **Packages directory**.
No native library, TTS model, external process or UniVRM is needed to play cues.

**Recorded:** attach `RecordedSpeechPlayer` to an object with an AudioSource.
Use `Play(AudioClip, TextAsset receipt, firstSample)` or assign the AudioClip
and receipt in the Inspector. Schema v1 receipts contain contiguous audio
spans and a terminal fade, optional ordered predictions, matching sample rate,
channels, length and PCM digest. Predictions require the matching signed
16-bit little-endian PCM SHA-256. Use an uncompressed import whose samples
match the receipt. A WAV alone does not generate visemes.

An explicit `Play` or `Cancel` call wins over the one-shot Inspector
auto-start, even when `Play` rejects its arguments. `Cancel` and natural
completion reset the currently owned mouth once and release it; an idle player
does not write to the mouth or stop another component's `AudioSource`. Set
`AnimateMouth` to false to send zero opening and a null prediction to custom
outputs.

**Streaming:** on Unity's main thread call `StreamingSpeechPlayer.Begin()`.
Feed the returned buffer from one producer with `TryAccept(record)` in
request order: begin, PCM / audio_span / optional viseme, terminal_fade and
end. Supply decoded signed little-endian 16-bit mono PCM via `PcmBytes`.
Records must not be mutated after submission. A rejected record is not a
valid continuation: cancel on the main thread. The audio thread reads PCM;
presentation maps the actual playback cursor to media samples. Underrun
silence does not advance that clock. Completed audio drains; cancel clears
the mouth. After `terminal_fade`, the stream is sealed and later PCM is
rejected. The fade duration is a presentation cue only; it does not add
samples or silence to the PCM timeline. No network or process protocol is part
of the player.

Both components accept a `SpeechMouthOutput` implementation. The optional
`LimiNode.SpeechAnimation.VRM0` assembly enables VRM 0.x mapping when the
consumer installs `com.vrmc.univrm` (0.131.4 used locally). Use
`Vrm0MouthOutput` as the output in the Inspector. VRM10 is not a runtime
dependency. Articulation uses the existing profile and 40 ms transition;
predictions remain estimates, not acoustic phoneme labels.

Import **Recorded Playback** in Package Manager for an asset-free example.
To discover the package's tests, add its name to the project's `testables`
array and run the Unity Test Runner.
