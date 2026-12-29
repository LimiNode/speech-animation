using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    [RequireComponent(typeof(AudioSource))]
    public class RecordedSpeechPlayer : MonoBehaviour
    {
        [SerializeField] private TextAsset receipt;
        [SerializeField] private bool animateMouth = true;
        [SerializeField] private SpeechMouthOutput output;

        private AudioSource source;
        private AudioClip playingClip;
        private RecordedSpeechReceipt playingReport;
        private ISpeechMouthOutput mouth;

        public bool AnimateMouth { get => animateMouth; set => animateMouth = value; }
        public string ActiveViseme => mouth?.ActiveViseme;
        public SpeechAnimationStreamRecord CurrentPrediction { get; private set; }
        public float MouthOpen { get; private set; }
        public float RawRms { get; private set; }

        protected virtual ISpeechMouthOutput CreateOutput() =>
            output != null ? output : GetComponent<ISpeechMouthOutput>();

        protected virtual void Start()
        {
            if (receipt != null && playingReport == null) Play();
        }

        public bool Play()
        {
            source = GetComponent<AudioSource>();
            return Play(source.clip, receipt);
        }

        public bool Play(AudioClip clip, TextAsset clipReceipt, int firstSample = 0)
        {
            source = GetComponent<AudioSource>();
            Cancel();
            source.clip = clip;
            receipt = clipReceipt;
            mouth = CreateOutput();
            if (!TryRead(receipt, out var report) || firstSample < 0 || firstSample >= clip.samples)
                return false;
            playingReport = report;
            playingClip = clip;
            source.timeSamples = firstSample;
            source.Play();
            return true;
        }

        public bool SwitchReceipt(TextAsset clipReceipt)
        {
            if (playingClip == null || source.clip != playingClip || !TryRead(clipReceipt, out var report))
                return false;
            receipt = clipReceipt;
            playingReport = report;
            ClearMouth();
            return true;
        }

        private bool TryRead(TextAsset asset, out RecordedSpeechReceipt report)
        {
            if (RecordedSpeechReceipt.TryRead(asset, source.clip, out report, out string error))
                return true;
            Debug.LogError(error, this);
            return false;
        }

        public void Cancel()
        {
            playingClip = null;
            playingReport = null;
            if (source != null) source.Stop();
            ClearMouth();
        }

        protected virtual void OnDisable() => Cancel();

        protected virtual void LateUpdate()
        {
            if (playingClip != null && source.clip == playingClip && source.isPlaying)
                PresentAt(source.timeSamples);
            else
                ClearMouth();
        }

        private void ClearMouth()
        {
            MouthOpen = RawRms = 0;
            CurrentPrediction = null;
            mouth?.ResetMouth();
        }

        public void PresentAt(int sample)
        {
            if (playingReport == null || playingClip == null || sample < 0 || sample >= playingClip.samples)
            {
                ClearMouth();
                return;
            }
            var cue = SpeechAnimationStreamBuffer.CueAt(
                playingReport.animation_receipts, playingReport.animation_receipts.Length - 1, sample);
            CurrentPrediction = SpeechAnimationStreamBuffer.CueAt(
                playingReport.predictions, playingReport.predictions?.Length ?? 0, sample);
            RawRms = cue?.raw_rms ?? 0;
            MouthOpen = cue?.activity == "active" ? cue.mouth_open : 0;
            mouth?.Apply(animateMouth ? MouthOpen : 0, CurrentPrediction, sample, playingClip.frequency);
        }
    }
}
