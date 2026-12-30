using System;

namespace LimiNode.SpeechAnimation
{
[Serializable]
public sealed class SpeechAnimationStreamRecord
{
    public string kind;
    public int schema_version;
    public long request_id;
    public int sample_rate;
    public int channels;
    public long first_sample;
    public int sample_count;
    // Wire decoders supply PCM bytes; base64 decoding belongs to the source.
    public long output_first_sample;
    public int output_sample_count;
    public long input_first_sample;
    public int input_sample_count;
    public float mouth_open;
    public float raw_rms;
    public string activity;
    public bool terminal;
    public int terminal_fade_sample_count;
    public string state;
    public string viseme;
    public float confidence;
    public string evidence;
    public byte[] PcmBytes { get; set; }
}
}
