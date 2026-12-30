using System.Collections;
using System;
using System.Security.Cryptography;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace LimiNode.SpeechAnimation.Tests
{
    // Test-only output. Model another player taking ownership by writing a sentinel value.
    public sealed class SpeechMouthProbe : SpeechMouthOutput
    {
        public override string ActiveViseme => null;
        public float Open { get; private set; }
        public SpeechAnimationStreamRecord Prediction { get; private set; }

        public override void Apply(float mouthOpen, SpeechAnimationStreamRecord prediction,
            long mediaSample, int sampleRate)
        {
            Open = mouthOpen;
            Prediction = prediction;
        }

        public int ResetCount { get; private set; }
        public Action OnNextReset { get; set; }

        public override void ResetMouth()
        {
            ++ResetCount;
            Open = 0;
            Prediction = null;
            var callback = OnNextReset;
            OnNextReset = null;
            callback?.Invoke();
        }
    }

    // Run in Play Mode with Unity audio enabled. No avatar, external assets or process required.
    public sealed class PlaybackOwnershipTests
    {
        private const int Rate = 24000;
        private GameObject go;
        private SpeechMouthProbe output;
        private AudioClip clip;
        private TextAsset receipt;

        [SetUp]
        public void SetUp()
        {
            go = new GameObject("Speech playback lifecycle test");
            go.AddComponent<AudioSource>().playOnAwake = false;
            output = go.AddComponent<SpeechMouthProbe>();
            clip = AudioClip.Create("Synthetic jaw fixture", Rate, 1, Rate, false);
            var report = new RecordedSpeechReceipt {
                schema_version = 1, sample_rate = Rate, channels = 1,
                pcm_end_sample = Rate, terminal_state = "completed",
                animation_receipts = new[] { Span(Rate, Rate), Fade(Rate, Rate) }
            };
            receipt = new TextAsset(JsonUtility.ToJson(report));
        }

        [TearDown]
        public void TearDown()
        {
            if (go != null) Object.DestroyImmediate(go);
            if (clip != null) Object.DestroyImmediate(clip);
            if (receipt != null) Object.DestroyImmediate(receipt);
        }

        [UnityTest]
        public IEnumerator RecordedCancelBeforeStartStaysCancelled()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            player.Cancel();
            yield return null;
            yield return null;
            // Do not infer success from the state of a headless audio device.
            player.PresentAt(0);
            Assert.That(player.MouthOpen, Is.Zero, "Start revived a cancelled clip.");
        }

        [UnityTest]
        public IEnumerator RejectedStartSampleCannotFallBackToSampleZero()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt, clip.samples), Is.False);
            yield return null;
            yield return null;
            player.PresentAt(0);
            Assert.That(player.MouthOpen, Is.Zero, "Start revived a rejected Play call.");
        }

        [UnityTest]
        public IEnumerator CancelledRecordedLeavesTheNextSpeakerAlone()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            yield return null; // Finish automatic startup before any explicit playback.
            Assert.That(player.Play(clip, receipt), Is.True);
            player.PresentAt(0);
            Assert.That(output.Open, Is.EqualTo(0.75f));
            player.Cancel();
            Assert.That(output.Open, Is.Zero, "The outgoing owner must reset its last pose.");
            output.Apply(0.5f, null, 0, Rate);
            yield return null;
            yield return null;
            Assert.That(output.Open, Is.EqualTo(0.5f), "Idle LateUpdate cleared another player.");
        }

        [Test]
        public void RejectedReplacementDoesNotInterruptCurrentPlayback()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            player.PresentAt(0);
            Assert.That(output.Open, Is.EqualTo(0.75f));

            var wrongLength = AudioClip.Create("Wrong length", Rate + 1, 1, Rate, false);
            try
            {
                LogAssert.Expect(LogType.Error, "Receipt ranges, predictions or PCM do not match the replay clip.");
                Assert.That(player.Play(wrongLength, receipt), Is.False);
                player.PresentAt(0);
                Assert.That(player.MouthOpen, Is.EqualTo(0.75f));
                Assert.That(output.Open, Is.EqualTo(0.75f));
            }
            finally
            {
                Object.DestroyImmediate(wrongLength);
            }
        }

        [Test]
        public void AnimateMouthFalseSuppressesPredictionForRecordedOutput()
        {
            var report = JsonUtility.FromJson<RecordedSpeechReceipt>(receipt.text);
            using (var hash = SHA256.Create())
                report.pcm_sha256 = BitConverter.ToString(hash.ComputeHash(new byte[Rate * 2]))
                    .Replace("-", "").ToLowerInvariant();
            report.predictions = new[] { new SpeechAnimationStreamRecord {
                kind = "viseme", request_id = 1, sample_rate = Rate,
                output_first_sample = 0, output_sample_count = Rate,
                viseme = "I", confidence = 0.8f, evidence = "predicted_pronunciation"
            }};
            var predictedReceipt = new TextAsset(JsonUtility.ToJson(report));
            try
            {
                var player = go.AddComponent<RecordedSpeechPlayer>();
                player.AnimateMouth = false;
                Assert.That(player.Play(clip, predictedReceipt), Is.True);
                player.PresentAt(0);
                Assert.That(player.MouthOpen, Is.EqualTo(0.75f));
                Assert.That(output.Open, Is.Zero);
                Assert.That(output.Prediction, Is.Null);
            }
            finally
            {
                Object.DestroyImmediate(predictedReceipt);
            }
        }

        [Test]
        public void NextStreamDoesNotResetThePreviousOwnerTwice()
        {
            var player = go.AddComponent<StreamingSpeechPlayer>();
            player.Begin(output);
            output.Apply(0.75f, null, 0, Rate);
            player.Cancel();
            Assert.That(output.Open, Is.Zero);
            output.Apply(0.5f, null, 0, Rate);
            var other = go.AddComponent<SpeechMouthProbe>();
            player.Begin(other);
            Assert.That(output.Open, Is.EqualTo(0.5f), "Begin reset the old, released output.");
        }

        [TestCase(24000)]
        [TestCase(48000)]
        public void PostFadePcmCannotEnterTheAudioQueue(int rate)
        {
            var buffer = SealedAudio(rate);
            Assert.That(buffer.TryAccept(Pcm(rate, 1)), Is.False);
            Assert.That(buffer.PcmSampleCount, Is.EqualTo(1));
            // Follow the documented rule: never continue after a rejected record.
        }

        [TestCase(24000)]
        [TestCase(48000)]
        public void CompletedStreamStillDrainsTheLastSample(int rate)
        {
            var buffer = SealedAudio(rate);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "end", request_id = 1, state = "completed"
            }), Is.True);
            Assert.That(buffer.ShouldStop(0), Is.False);
            var data = new float[2];
            buffer.ReadPcm(data);
            Assert.That(data, Is.EqualTo(new[] { 0.5f, 0f }));
            Assert.That(buffer.ShouldStop(0), Is.False);
            Assert.That(buffer.ShouldStop(1), Is.True);
        }

        [UnityTest]
        public IEnumerator LiveConflictBeforePcmLeavesTheNextPoseAlone()
        {
            var source = go.GetComponent<AudioSource>();
            var live = go.AddComponent<StreamingSpeechPlayer>();
            Assert.That(source.clip, Is.Null);
            live.Begin(output);

            // The new owner installs its clip and presents before Live.LateUpdate.
            // No audio device or frame ordering between two real players is needed.
            source.clip = clip;
            output.Apply(0.5f, null, 0, Rate);
            int resets = output.ResetCount;
            yield return null;
            yield return null;

            Assert.That(live.EndState, Is.EqualTo("error"));
            Assert.That(source.clip, Is.SameAs(clip));
            Assert.That(output.ResetCount, Is.EqualTo(resets), "Rejected stream reset the new pose.");
            Assert.That(output.Open, Is.EqualTo(0.5f));
        }

        [Test]
        public void RecordedCancelAndDisableReleaseExactlyOnce()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            player.PresentAt(0);
            int before = output.ResetCount;
            player.Cancel();
            Assert.That(output.ResetCount, Is.EqualTo(before + 1));
            output.Apply(0.5f, null, 0, Rate);
            player.Cancel();
            player.enabled = false;
            Assert.That(output.ResetCount, Is.EqualTo(before + 1));
            Assert.That(output.Open, Is.EqualTo(0.5f));
        }

        [Test]
        public void RecordedPlayAcceptedInsideResetKeepsItsOutput()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            player.PresentAt(0);
            bool called = false;
            bool accepted = false;
            output.OnNextReset = () =>
            {
                called = true;
                accepted = player.Play(clip, receipt);
            };
            player.Cancel();
            Assert.That(called, Is.True);
            // A documented rejection of reentrant Play is also a valid contract.
            if (!accepted)
            {
                Assert.That(output.Open, Is.Zero);
                Assert.That(player.Play(clip, receipt), Is.True, "Ordinary retry should still work.");
            }
            player.PresentAt(0);
            Assert.That(player.MouthOpen, Is.EqualTo(0.75f));
            Assert.That(output.Open, Is.EqualTo(0.75f), "Outer Release discarded the new output.");
        }

        [TestCase(4095, 24000)]
        [TestCase(4096, 24000)]
        [TestCase(4097, 24000)]
        [TestCase(4097, 48000)]
        [TestCase(8195, 48000)]
        public void PagedPcmWrapUnderrunAndResumePreserveSamples(int capacity, int rate)
        {
            var buffer = new SpeechAnimationStreamBuffer(capacity, 4);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "begin", request_id = 1, schema_version = 1, sample_rate = rate, channels = 1
            }), Is.True);

            int written = 0, consumed = 0, cursor = 0;
            short Sample(int index) => unchecked((short)(index * 7919 + 1033));
            void Push(int count)
            {
                var bytes = new byte[count * 2];
                for (int i = 0; i < count; ++i)
                {
                    short value = Sample(written + i);
                    bytes[2 * i] = unchecked((byte)value);
                    bytes[2 * i + 1] = unchecked((byte)(value >> 8));
                }
                Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                    kind = "pcm", request_id = 1, sample_rate = rate,
                    first_sample = written, sample_count = count, PcmBytes = bytes
                }), Is.True);
                written += count;
            }

            void Pull(int count)
            {
                var data = new float[count];
                Array.Fill(data, float.NaN);
                buffer.ReadPcm(data);
                for (int i = 0; i < count; ++i)
                {
                    int media = consumed < written ? consumed++ : -1;
                    float expected = media < 0 ? 0f : Sample(media) / 32768f;
                    long actualMedia = buffer.MediaSampleAt(cursor);
                    if (data[i] != expected || actualMedia != media)
                        Assert.Fail($"Output {cursor}: expected {expected} at {media}, got {data[i]} at {actualMedia}.");
                    ++cursor;
                }
            }

            Push(capacity - 1);
            Pull(capacity - 2); // Keep one unread sample.
            Push(capacity - 1); // Fill the last slot and wrap, exactly filling the ring.
            Pull(capacity + 2); // Two zeros with no media position.
            Push(3);            // Cross the end again after the underrun.
            Pull(3);
            Assert.That(consumed, Is.EqualTo(written));
            Assert.That(buffer.PcmSampleCount, Is.EqualTo(written));
        }

        private RecordedSpeechPlayer InspectorPlayer(bool playOnAwake)
        {
            go.SetActive(false);
            var source = go.GetComponent<AudioSource>();
            source.clip = clip;
            source.playOnAwake = playOnAwake;
            source.loop = true;
            var player = go.AddComponent<RecordedSpeechPlayer>();
            JsonUtility.FromJsonOverwrite(JsonUtility.ToJson(new ReceiptBinding { receipt = receipt }), player);
            return player;
        }

        [Serializable]
        private class ReceiptBinding
        {
            public TextAsset receipt;
        }

        [UnityTest]
        public IEnumerator InspectorStartsOnceAndCompletesWithoutLooping()
        {
            var player = InspectorPlayer(false);
            go.SetActive(true);
            yield return null;
            yield return null;
            var source = go.GetComponent<AudioSource>();
            Assert.That(source.loop, Is.False);
            Assert.That(source.isPlaying, Is.True);
            player.PresentAt(0);
            Assert.That(output.Open, Is.EqualTo(0.75f));
            float deadline = Time.realtimeSinceStartup + 4;
            while (source.isPlaying && Time.realtimeSinceStartup < deadline) yield return null;
            yield return null;
            Assert.That(source.isPlaying, Is.False);
            Assert.That(output.ResetCount, Is.EqualTo(1));
            player.enabled = false;
            player.enabled = true;
            yield return null;
            Assert.That(output.ResetCount, Is.EqualTo(1));
            Assert.That(source.isPlaying, Is.False);
        }

        [UnityTest]
        public IEnumerator PlayOnAwakeConflictWarnsAndLeavesAudioAlone()
        {
            var player = InspectorPlayer(true);
            var source = go.GetComponent<AudioSource>();
            LogAssert.Expect(LogType.Warning, "Recorded auto-start skipped: AudioSource is busy. Disable Play On Awake and Loop.");
            go.SetActive(true);
            yield return null;
            yield return null;
            Assert.That(source.isPlaying, Is.True);
            Assert.That(source.loop, Is.True);
            player.Cancel();
            Assert.That(source.isPlaying, Is.True);
            Assert.That(output.ResetCount, Is.Zero);
        }

        [Test]
        public void BusySourceRejectsLiveWithoutTakingOwnership()
        {
            var source = go.GetComponent<AudioSource>();
            source.clip = clip;
            source.Play();
            Assert.That(source.isPlaying, Is.True);
            output.Apply(0.5f, null, 0, Rate);
            var live = go.AddComponent<StreamingSpeechPlayer>();
            live.Begin(output);
            live.Cancel();
            Assert.That(live.EndState, Is.EqualTo("error"));
            Assert.That(source.isPlaying, Is.True);
            Assert.That(source.clip, Is.SameAs(clip));
            Assert.That(output.Open, Is.EqualTo(0.5f));
            Assert.That(output.ResetCount, Is.Zero);
        }

        [TestCase(true)]
        [TestCase(false)]
        public void LossBeforeFirstPcmSurvivesCancelOrDisable(bool disable)
        {
            var live = go.AddComponent<StreamingSpeechPlayer>();
            live.Begin(output);
            go.GetComponent<AudioSource>().clip = clip;
            output.Apply(0.5f, null, 0, Rate);
            if (disable) live.enabled = false;
            else live.Cancel();
            Assert.That(output.ResetCount, Is.Zero);
            Assert.That(output.Open, Is.EqualTo(0.5f));
        }

        [Test]
        public void ReplacementCannotOverwriteAPlayFromReset()
        {
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            var nested = AudioClip.Create("Nested", Rate, 1, Rate, false);
            try
            {
                output.OnNextReset = () => Assert.That(player.Play(nested, receipt), Is.True);
                Assert.That(player.Play(clip, receipt), Is.False);
                Assert.That(go.GetComponent<AudioSource>().clip, Is.SameAs(nested));
                player.PresentAt(0);
                Assert.That(output.Open, Is.EqualTo(0.75f));
            }
            finally
            {
                player.Cancel();
                Object.DestroyImmediate(nested);
            }
        }

        [UnityTest]
        public IEnumerator ExternalPauseAcrossAFrameReleasesRecorded()
        {
            var source = go.GetComponent<AudioSource>();
            var player = go.AddComponent<RecordedSpeechPlayer>();
            Assert.That(player.Play(clip, receipt), Is.True);
            source.Pause();
            yield return null;
            yield return null;
            Assert.That(output.ResetCount, Is.EqualTo(1));
            output.Apply(0.5f, null, 0, Rate);
            source.UnPause();
            yield return null;
            player.PresentAt(0);
            player.Cancel();
            Assert.That(source.isPlaying, Is.True);
            Assert.That(output.Open, Is.EqualTo(0.5f));
            Assert.That(output.ResetCount, Is.EqualTo(1));
        }

        private SpeechAnimationStreamBuffer StartLive(StreamingSpeechPlayer live)
        {
            var buffer = live.Begin(output);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "begin", request_id = 1, schema_version = 1, sample_rate = Rate, channels = 1
            }), Is.True);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "pcm", request_id = 1, sample_rate = Rate, sample_count = Rate, PcmBytes = new byte[2 * Rate]
            }), Is.True);
            Assert.That(buffer.TryAccept(Span(Rate, Rate)), Is.True);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "viseme", request_id = 1, sample_rate = Rate, output_sample_count = Rate,
                confidence = 1, viseme = "U", evidence = "predicted_pronunciation"
            }), Is.True);
            return buffer;
        }

        [UnityTest]
        public IEnumerator LiveMuteAndExternalPauseReleaseOnlyOwnedOutput()
        {
            var live = go.AddComponent<StreamingSpeechPlayer>();
            var source = go.GetComponent<AudioSource>();
            StartLive(live);
            float deadline = Time.realtimeSinceStartup + 4;
            while (output.Prediction == null && Time.realtimeSinceStartup < deadline) yield return null;
            Assert.That(output.Prediction?.viseme, Is.EqualTo("U"));
            live.AnimateMouth = false;
            yield return null;
            yield return null;
            Assert.That(output.Prediction, Is.Null);
            Assert.That(output.Open, Is.Zero);
            source.Pause();
            yield return null;
            yield return null;
            Assert.That(live.EndState, Is.EqualTo("error"));
            Assert.That(source.clip, Is.Null);
            source.UnPause();
            Assert.That(source.isPlaying, Is.False);
            live.Cancel();
            Assert.That(output.ResetCount, Is.EqualTo(1));
        }

        [UnityTest]
        public IEnumerator RecordedAndLiveHandOverInBothOrders()
        {
            var recorded = go.AddComponent<RecordedSpeechPlayer>();
            var live = go.AddComponent<StreamingSpeechPlayer>();
            var source = go.GetComponent<AudioSource>();
            // Invoke just the requested tick: SendMessage would run both on this GameObject.
            void Tick(MonoBehaviour owner) => owner.GetType().GetMethod("LateUpdate",
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)
                .Invoke(owner, null);
            for (int pass = 0; pass < 2; ++pass)
            {
                void PresentBoth()
                {
                    if (pass == 0) { Tick(recorded); Tick(live); }
                    else { Tick(live); Tick(recorded); }
                }
                Assert.That(recorded.Play(clip, receipt), Is.True);
                recorded.PresentAt(0);
                Assert.That(output.Open, Is.EqualTo(0.75f));
                recorded.Cancel();
                var old = StartLive(live);
                float deadline = Time.realtimeSinceStartup + 4;
                while (output.Prediction == null && Time.realtimeSinceStartup < deadline) yield return null;
                PresentBoth();
                Assert.That(output.Prediction?.viseme, Is.EqualTo("U"));
                live.Cancel();
                Assert.That(source.clip, Is.Null);
                Assert.That(recorded.Play(clip, receipt), Is.True);
                Assert.That(old.TryAccept(Pcm(Rate, Rate)), Is.True);
                yield return null;
                yield return null;
                PresentBoth();
                Assert.That(source.clip, Is.SameAs(clip));
                Assert.That(output.Open, Is.EqualTo(0.75f));
                Assert.That(output.Prediction, Is.Null);
                Assert.That(output.ResetCount, Is.EqualTo(3 * pass + 2));
                recorded.Cancel();
            }
        }

        [UnityTest]
        public IEnumerator LiveLosingAnActiveClipDoesNotStopOrResetTheNewOwner()
        {
            var live = go.AddComponent<StreamingSpeechPlayer>();
            var source = go.GetComponent<AudioSource>();
            StartLive(live);
            float deadline = Time.realtimeSinceStartup + 4;
            while (output.Prediction == null && Time.realtimeSinceStartup < deadline) yield return null;
            Assert.That(output.Prediction?.viseme, Is.EqualTo("U"));
            source.clip = clip;
            source.Play();
            output.Apply(0.5f, null, 0, Rate);
            yield return null;
            yield return null;
            Assert.That(live.EndState, Is.EqualTo("error"));
            Assert.That(source.clip, Is.SameAs(clip));
            Assert.That(source.isPlaying, Is.True);
            Assert.That(output.ResetCount, Is.Zero);
            Assert.That(output.Open, Is.EqualTo(0.5f));
        }

        private static SpeechAnimationStreamBuffer SealedAudio(int rate)
        {
            var buffer = new SpeechAnimationStreamBuffer(4, 4);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "begin", request_id = 1, schema_version = 1, sample_rate = rate, channels = 1
            }), Is.True);
            Assert.That(buffer.TryAccept(Pcm(rate, 0)), Is.True);
            Assert.That(buffer.TryAccept(Span(rate, 1)), Is.True);
            Assert.That(buffer.TryAccept(Fade(rate, 1)), Is.True);
            return buffer;
        }

        private static SpeechAnimationStreamRecord Pcm(int rate, int first) =>
            new SpeechAnimationStreamRecord {
                kind = "pcm", request_id = 1, sample_rate = rate, first_sample = first,
                sample_count = 1, PcmBytes = new byte[] { 0, 64 }
            };

        private static SpeechAnimationStreamRecord Span(int rate, int count) =>
            new SpeechAnimationStreamRecord {
                kind = "audio_span", request_id = 1, sample_rate = rate, input_sample_count = count,
                output_sample_count = count, activity = "active", mouth_open = 0.75f
            };

        private static SpeechAnimationStreamRecord Fade(int rate, int first) =>
            new SpeechAnimationStreamRecord {
                kind = "terminal_fade", request_id = 1, sample_rate = rate, terminal = true,
                input_first_sample = first, output_first_sample = first, terminal_fade_sample_count = 1
            };
    }
}
