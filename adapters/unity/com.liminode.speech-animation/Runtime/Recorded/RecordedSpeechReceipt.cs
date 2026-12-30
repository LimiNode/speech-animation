using System;
using System.Security.Cryptography;
using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    [Serializable]
    public sealed class RecordedSpeechReceipt
    {
        public int schema_version = 0;
        public int sample_rate = 0;
        public int channels = 0;
        public long pcm_end_sample = 0;
        public string terminal_state = null;
        public string pcm_sha256 = null;
        public SpeechAnimationStreamRecord[] animation_receipts = null;
        public SpeechAnimationStreamRecord[] predictions = null;

        public static bool TryRead(TextAsset receipt, AudioClip clip, out RecordedSpeechReceipt report,
            out string error)
        {
            report = null;
            if (receipt == null || clip == null)
            {
                error = "An AudioClip and its receipt are required.";
                return false;
            }
            try
            {
                var parsed = JsonUtility.FromJson<RecordedSpeechReceipt>(receipt.text);
                if (parsed != null && parsed.MatchesClip(clip))
                {
                    report = parsed;
                    error = null;
                    return true;
                }
            }
            catch (ArgumentException exception)
            {
                error = $"Invalid speech animation receipt: {exception.Message}";
                return false;
            }
            error = "Receipt ranges, predictions or PCM do not match the replay clip.";
            return false;
        }

        public bool MatchesClip(AudioClip clip)
        {
            if (clip == null || schema_version != 1 || terminal_state != "completed" ||
                sample_rate != clip.frequency || channels != clip.channels ||
                pcm_end_sample != clip.samples || animation_receipts == null ||
                animation_receipts.Length < 2)
                return false;

            long nextSample = 0;
            long request = animation_receipts[0]?.request_id ?? 0;
            for (int index = 0; index < animation_receipts.Length; index++)
            {
                var cue = animation_receipts[index];
                if (cue == null || request <= 0 || cue.request_id != request ||
                    cue.sample_rate != clip.frequency || cue.output_first_sample != nextSample ||
                    cue.input_first_sample != nextSample || cue.input_sample_count != cue.output_sample_count ||
                    float.IsNaN(cue.mouth_open) || cue.mouth_open < 0 || cue.mouth_open > 1)
                    return false;

                if (index == animation_receipts.Length - 1)
                {
                    if (cue.kind != "terminal_fade" || !cue.terminal || cue.output_sample_count != 0 ||
                        cue.terminal_fade_sample_count <= 0 || nextSample != clip.samples)
                        return false;
                    break;
                }

                if (cue.kind != "audio_span" || cue.terminal || cue.output_sample_count <= 0 ||
                    (cue.activity != "active" && cue.activity != "silence") ||
                    cue.output_sample_count > clip.samples - nextSample)
                    return false;
                nextSample += cue.output_sample_count;
            }
            long predictionEnd = 0;
            foreach (var prediction in predictions ?? Array.Empty<SpeechAnimationStreamRecord>())
            {
                if (!SpeechAnimationStreamBuffer.ValidPrediction(prediction, request, clip.frequency, predictionEnd) ||
                    prediction.output_first_sample + prediction.output_sample_count > clip.samples)
                    return false;
                predictionEnd = prediction.output_first_sample + prediction.output_sample_count;
            }

            // Old jaw-only fixtures remain playable; any supplied digest must match the imported PCM.
            return string.IsNullOrEmpty(pcm_sha256)
                ? !(predictions?.Length > 0)
                : pcm_sha256.Length == 64 && pcm_sha256 == PcmDigest(clip);
        }

        private static string PcmDigest(AudioClip clip)
        {
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            const int block = 4096;
            var samples = new float[Math.Min(clip.samples, block) * clip.channels];
            var bytes = new byte[samples.Length * 2];
            for (int first = 0; first < clip.samples;)
            {
                int count = Math.Min(block, clip.samples - first);
                // GetData wraps at the clip end; hash only the samples actually in range.
                if (!clip.GetData(samples, first))
                    return null;
                for (int i = 0; i < count * clip.channels; ++i)
                {
                    int sample = Mathf.Clamp(Mathf.RoundToInt(samples[i] * 32768f), -32768, 32767);
                    bytes[2 * i] = unchecked((byte)sample);
                    bytes[2 * i + 1] = unchecked((byte)(sample >> 8));
                }
                hash.AppendData(bytes, 0, count * clip.channels * 2);
                first += count;
            }
            return BitConverter.ToString(hash.GetHashAndReset()).Replace("-", "").ToLowerInvariant();
        }
    }
}
