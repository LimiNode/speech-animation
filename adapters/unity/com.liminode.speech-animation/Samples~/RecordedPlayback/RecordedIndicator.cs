using LimiNode.SpeechAnimation;
using UnityEngine;

// Put this on a GameObject and enter Play Mode. No scene or external audio needed.
[RequireComponent(typeof(RecordedSpeechPlayer))]
public sealed class RecordedIndicator : MonoBehaviour
{
    private AudioClip tone;
    private TextAsset receipt;
    private RecordedSpeechPlayer player;

    private void Start()
    {
        const int rate = 24000;
        var samples = new float[rate];
        for (int i = rate / 4; i < 3 * rate / 4; i++)
            samples[i] = 0.1f * Mathf.Sin(2 * Mathf.PI * 200 * i / rate);
        tone = AudioClip.Create("Synthetic speech cue", samples.Length, 1, rate, false);
        tone.SetData(samples, 0);
        SpeechAnimationStreamRecord Span(int first, int count, bool active) => new SpeechAnimationStreamRecord {
            kind = "audio_span", request_id = 1, sample_rate = rate, input_first_sample = first,
            output_first_sample = first, input_sample_count = count, output_sample_count = count,
            mouth_open = active ? 0.7f : 0, activity = active ? "active" : "silence"
        };
        var report = new RecordedSpeechReceipt {
            schema_version = 1, sample_rate = rate, channels = 1, pcm_end_sample = rate,
            terminal_state = "completed",
            animation_receipts = new[] { Span(0, rate / 4, false), Span(rate / 4, rate / 2, true),
                Span(3 * rate / 4, rate / 4, false), new SpeechAnimationStreamRecord {
                    kind = "terminal_fade", request_id = 1, sample_rate = rate, terminal = true,
                    output_first_sample = rate, input_first_sample = rate, terminal_fade_sample_count = 1 } }
        };
        receipt = new TextAsset(JsonUtility.ToJson(report));
        player = GetComponent<RecordedSpeechPlayer>();
        player.Play(tone, receipt);
    }

    private void OnGUI()
    {
        if (player == null) return;
        GUI.Label(new Rect(12, 12, 300, 24), $"Mouth: {player.MouthOpen:F2}   Viseme: {player.CurrentPrediction?.viseme ?? "none"}");
        if (GUI.Button(new Rect(12, 40, 100, 26), "Replay")) player.Play(tone, receipt);
    }

    private void OnDestroy()
    {
        if (tone != null) Destroy(tone);
        if (receipt != null) Destroy(receipt);
    }
}
