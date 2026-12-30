using System;
using System.Security.Cryptography;
using NUnit.Framework;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LimiNode.SpeechAnimation.Tests
{
    public sealed class RecordedSpeechReceiptTests
    {
        [TestCase(24000)]
        [TestCase(48000)]
        public void RecordedPlaybackBindsToPcmAndSelectsHalfOpenRanges(int rate)
        {
            int hop = rate / 100;
            int length = 2 * hop;
            var go = new GameObject("Recorded test");
            var clip = AudioClip.Create("Test PCM", length, 1, rate, false);
            var changed = AudioClip.Create("Different PCM at the same rate", length, 1, rate, false);
            TextAsset receipt = null;
            try
            {
                var samples = new float[length];
                Assert.That(clip.SetData(samples, 0), Is.True);
                samples[hop] = 0.125f;
                Assert.That(changed.SetData(samples, 0), Is.True);
                using var sha = SHA256.Create();
                var digest = BitConverter.ToString(sha.ComputeHash(new byte[length * 2]))
                    .Replace("-", "").ToLowerInvariant();
                var spans = new SpeechAnimationStreamRecord[3];
                for (int i = 0; i < spans.Length; ++i)
                    spans[i] = new SpeechAnimationStreamRecord {
                        kind = i == 2 ? "terminal_fade" : "audio_span", request_id = 1, sample_rate = rate,
                        output_first_sample = i * hop, input_first_sample = i * hop,
                        output_sample_count = i == 2 ? 0 : hop, input_sample_count = i == 2 ? 0 : hop,
                        activity = i == 0 ? "active" : "silence", mouth_open = 0.7f,
                        terminal = i == 2, terminal_fade_sample_count = i == 2 ? hop : 0,
                    };
                var predicted = new SpeechAnimationStreamRecord {
                    kind = "viseme", request_id = 1, sample_rate = rate, output_sample_count = hop,
                    confidence = 0.6f, viseme = "I", evidence = "predicted_pronunciation",
                };
                var report = new RecordedSpeechReceipt {
                    schema_version = 1, terminal_state = "completed", pcm_end_sample = length,
                    channels = 1, sample_rate = rate, pcm_sha256 = digest, animation_receipts = spans,
                    predictions = new[] { predicted },
                };
                receipt = new TextAsset(JsonUtility.ToJson(report));
                Assert.That(RecordedSpeechReceipt.TryRead(receipt, changed, out _, out _), Is.False);
                spans[2].output_first_sample--;
                Assert.That(report.MatchesClip(clip), Is.False, "Terminal fade does not extend the PCM timeline.");

                var player = go.AddComponent<RecordedSpeechPlayer>();
                Assert.That(player.Play(clip, receipt), Is.True);
                player.PresentAt(hop - 1);
                Assert.That(player.MouthOpen, Is.EqualTo(0.7f));
                Assert.That(player.CurrentPrediction.viseme, Is.EqualTo("I"));
                player.PresentAt(hop);
                Assert.That(player.MouthOpen, Is.Zero);
                Assert.That(player.CurrentPrediction, Is.Null);
                player.PresentAt(0);
                player.Cancel();
                Assert.That(player.MouthOpen, Is.Zero);
                Assert.That(player.CurrentPrediction, Is.Null);
                Assert.That(go.GetComponent<AudioSource>().isPlaying, Is.False);
            }
            finally
            {
                Object.DestroyImmediate(go);
                if (receipt != null) Object.DestroyImmediate(receipt);
                Object.DestroyImmediate(clip);
                Object.DestroyImmediate(changed);
            }
        }
    }
}
