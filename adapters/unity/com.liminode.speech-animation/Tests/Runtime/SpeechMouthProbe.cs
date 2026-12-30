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

        public override void ResetMouth()
        {
            Open = 0;
            Prediction = null;
        }
    }

    // Run in Play Mode. No avatar, audio device observations, external assets or process required.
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
