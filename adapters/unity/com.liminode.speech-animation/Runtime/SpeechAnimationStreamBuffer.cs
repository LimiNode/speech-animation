using System;
using System.Threading;

// Single producer, single audio reader, and one presentation reader.
namespace LimiNode.SpeechAnimation
{
public sealed class SpeechAnimationStreamBuffer
{
    private const int PositionHistory = 1 << 17;
    private const int PageSamples = 4096;
    private readonly int pcmCapacity;
    private readonly int cueCapacity;
    private readonly float[][] pcm;
    private Cue[] cues;
    private SpeechAnimationStreamRecord[] predictions;
    private readonly long[] outputPositions = new long[PositionHistory];
    private long request;
    private int sampleRate;
    private int pcmWritten;
    private int pcmRead;
    private int cueCount;
    private int nextCueSample;
    private int predictionCount;
    private long predictionEnd;
    private bool hasFade;
    private int outputWritten;
    private int lastRealOutputEnd;
    private volatile string endState;

    public SpeechAnimationStreamBuffer(int pcmCapacity = 1440000, int cueCapacity = 65536)
    {
        if (pcmCapacity <= 0 || cueCapacity <= 0) throw new ArgumentOutOfRangeException();
        this.pcmCapacity = pcmCapacity;
        this.cueCapacity = cueCapacity;
        pcm = new float[1 + (pcmCapacity - 1) / PageSamples][];
        cues = new Cue[Math.Min(cueCapacity, 256)];
        predictions = new SpeechAnimationStreamRecord[cues.Length];
    }

    public int SampleRate => Volatile.Read(ref sampleRate);
    public bool HasPcm => Volatile.Read(ref pcmWritten) > 0;
    public string EndState => endState;

    public int PcmSampleCount => Volatile.Read(ref pcmWritten);

    public bool TryAccept(SpeechAnimationStreamRecord record)
    {
        if (record == null || endState != null)
            return false;
        if (record.kind == "begin")
        {
            if (request != 0 || record.request_id <= 0 || record.schema_version != 1 ||
                record.channels != 1 || record.sample_rate < 8000 || record.sample_rate > 96000 ||
                record.first_sample != 0)
                return false;
            request = record.request_id;
            Volatile.Write(ref sampleRate, record.sample_rate);
            return true;
        }
        if (request == 0 || request != record.request_id)
            return false;

        switch (record.kind)
        {
            case "pcm":
                return AppendPcm(record);
            case "audio_span":
                return AppendCue(record);
            case "viseme":
                return AppendPrediction(record);
            case "terminal_fade":
                if (hasFade || !record.terminal || record.sample_rate != sampleRate ||
                    record.output_first_sample != nextCueSample || record.input_first_sample != nextCueSample ||
                    record.output_sample_count != 0 || record.input_sample_count != 0 ||
                    record.terminal_fade_sample_count <= 0)
                    return false;
                hasFade = true;
                return true;
            case "end":
                if (record.state == "completed" &&
                    (!hasFade || nextCueSample != pcmWritten || predictionEnd > pcmWritten))
                    return false;
                if (record.state != "completed" && record.state != "cancelled" && record.state != "error")
                    return false;
                endState = record.state;
                return true;
            default:
                return false;
        }
    }

    private bool AppendPcm(SpeechAnimationStreamRecord record)
    {
        int count = record.sample_count;
        byte[] bytes = record.PcmBytes;
        if (hasFade || record.sample_rate != sampleRate || record.first_sample != pcmWritten ||
            count <= 0 || count > pcmCapacity - (pcmWritten - Volatile.Read(ref pcmRead)) ||
            count > int.MaxValue - pcmWritten || bytes == null || bytes.Length != count * 2L)
            return false;

        // Only the producer allocates. A page is never moved, shared with
        // another request or recycled while an audio callback can read it.
        int slot = pcmWritten % pcmCapacity;
        for (int i = 0; i < count;)
        {
            int page = slot / PageSamples;
            int offset = slot % PageSamples;
            var samples = pcm[page] ??= new float[Math.Min(PageSamples, pcmCapacity - page * PageSamples)];
            int length = Math.Min(samples.Length - offset, count - i);
            for (int j = 0; j < length; j++, i++)
            {
                short value = unchecked((short)(bytes[2 * i] | (bytes[2 * i + 1] << 8)));
                samples[offset + j] = value / 32768f;
            }
            slot = (slot + length) % pcmCapacity;
        }
        Volatile.Write(ref pcmWritten, pcmWritten + count);
        return true;
    }

    private bool AppendCue(SpeechAnimationStreamRecord record)
    {
        if (hasFade || record.terminal || record.sample_rate != sampleRate ||
            record.output_first_sample != nextCueSample || record.input_first_sample != nextCueSample ||
            record.output_sample_count <= 0 || record.input_sample_count != record.output_sample_count ||
            record.output_sample_count > int.MaxValue - nextCueSample || cueCount == cueCapacity ||
            float.IsNaN(record.mouth_open) || record.mouth_open < 0 || record.mouth_open > 1 ||
            (record.activity != "silence" && record.activity != "active"))
            return false;

        // Append-only arrays: publish any resized copy before the count.
        if (cueCount == cues.Length)
            Array.Resize(ref cues, Math.Min(cueCapacity, cueCount * 2));
        int first = nextCueSample;
        nextCueSample += record.output_sample_count;
        cues[cueCount] = new Cue(first, nextCueSample, record.activity == "active" ? record.mouth_open : 0);
        Volatile.Write(ref cueCount, cueCount + 1);
        return true;
    }

    private bool AppendPrediction(SpeechAnimationStreamRecord record)
    {
        if (hasFade || predictionCount == cueCapacity ||
            !ValidPrediction(record, request, SampleRate, predictionEnd))
            return false;

        if (predictionCount == predictions.Length)
            Array.Resize(ref predictions, Math.Min(cueCapacity, predictionCount * 2));
        predictionEnd = record.output_first_sample + record.output_sample_count;
        predictions[predictionCount] = record;
        Volatile.Write(ref predictionCount, predictionCount + 1);
        return true;
    }

    internal static bool ValidPrediction(SpeechAnimationStreamRecord record, long request, int rate, long previousEnd) =>
        record != null && record.kind == "viseme" && record.request_id == request &&
        record.sample_rate == rate && !record.terminal && record.evidence == "predicted_pronunciation" &&
        (record.viseme is "A" or "I" or "U" or "E" or "O" or "Closed" or "FV") &&
        record.output_first_sample >= previousEnd && record.output_sample_count > 0 &&
        record.output_first_sample <= int.MaxValue - record.output_sample_count &&
        record.confidence >= 0 && record.confidence <= 1;

    public void ReadPcm(float[] data)
    {
        int first = pcmRead;
        int count = Math.Min(Volatile.Read(ref pcmWritten) - first, data.Length);
        int slot = first % pcmCapacity;
        for (int i = 0; i < count;)
        {
            var samples = pcm[slot / PageSamples];
            int offset = slot % PageSamples;
            int length = Math.Min(samples.Length - offset, count - i);
            Array.Copy(samples, offset, data, i, length);
            slot = (slot + length) % pcmCapacity;
            i += length;
        }
        Array.Clear(data, count, data.Length - count);
        for (int i = 0; i < data.Length; i++)
        {
            int output = outputWritten + i;
            uint media = i < count ? (uint)(first + i + 1) : 0;
            // Store the output index with its mapping so a wrapped slot cannot produce a stale cue.
            long position = ((long)(output + 1) << 32) | media;
            Volatile.Write(ref outputPositions[output & (PositionHistory - 1)], position);
        }
        if (count != 0)
        {
            Volatile.Write(ref lastRealOutputEnd, outputWritten + count);
            Volatile.Write(ref pcmRead, first + count);
        }
        outputWritten += data.Length;
    }

    public long MediaSampleAt(int outputSample)
    {
        if (outputSample < 0)
            return -1;
        long position = Volatile.Read(ref outputPositions[outputSample & (PositionHistory - 1)]);
        return (position >> 32) == (long)outputSample + 1 ? (long)(uint)position - 1 : -1;
    }

    public float MouthAtMediaSample(long media)
    {
        if (media < 0)
            return 0;
        int first = 0;
        int last = Volatile.Read(ref cueCount) - 1;
        while (first <= last)
        {
            int middle = first + (last - first) / 2;
            Cue cue = cues[middle];
            if (media < cue.First)
                last = middle - 1;
            else if (media >= cue.End)
                first = middle + 1;
            else
                return cue.Mouth;
        }
        return 0;
    }

    public SpeechAnimationStreamRecord PredictionAt(long mediaSample)
    {
        int count = Volatile.Read(ref predictionCount);
        return CueAt(predictions, count, mediaSample);
    }

    internal static SpeechAnimationStreamRecord CueAt(SpeechAnimationStreamRecord[] records, int count, long sample)
    {
        int low = 0;
        int high = count - 1;
        while (low <= high)
        {
            int middle = low + (high - low) / 2;
            var cue = records[middle];
            if (sample < cue.output_first_sample)
                high = middle - 1;
            else if (sample >= cue.output_first_sample + cue.output_sample_count)
                low = middle + 1;
            else
                return cue;
        }
        return null;
    }

    public bool ShouldStop(int outputSample) =>
        endState == "completed" && Volatile.Read(ref pcmRead) == Volatile.Read(ref pcmWritten) &&
        outputSample >= Volatile.Read(ref lastRealOutputEnd);

    private readonly struct Cue
    {
        public readonly int First;
        public readonly int End;
        public readonly float Mouth;

        public Cue(int first, int end, float mouth)
        {
            First = first;
            End = end;
            Mouth = mouth;
        }
    }
}
}
