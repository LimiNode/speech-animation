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
        private bool explicitCommand;

        public bool AnimateMouth { get => animateMouth; set => animateMouth = value; }
        public string ActiveViseme => mouth?.ActiveViseme;
        public SpeechAnimationStreamRecord CurrentPrediction { get; private set; }
        public float MouthOpen { get; private set; }
        public float RawRms { get; private set; }

        protected virtual ISpeechMouthOutput CreateOutput() =>
            output != null ? output : GetComponent<ISpeechMouthOutput>();

        protected virtual void Start()
        {
            if (explicitCommand || receipt == null) return;
            var audio = GetComponent<AudioSource>();
            if (audio.resource != null && audio.isPlaying)
            {
                Debug.LogWarning("Recorded auto-start skipped: AudioSource is busy. Disable Play On Awake and Loop.", this);
                return;
            }
            Play();
        }

        public bool Play()
        {
            return Play(GetComponent<AudioSource>().clip, receipt);
        }

        public bool Play(AudioClip clip, TextAsset clipReceipt, int firstSample = 0)
        {
            // Even a rejected command supersedes the pending Inspector auto-start.
            // Validate before touching the current playback or its output.
            explicitCommand = true;
            if (!isActiveAndEnabled || clip == null || firstSample < 0 || firstSample >= clip.samples ||
                !TryRead(clipReceipt, clip, out var report))
                return false;
            source = GetComponent<AudioSource>();
            var previous = source.resource;
            if (!source.isActiveAndEnabled || (previous != null && previous != playingClip && source.isPlaying))
                return false;
            Cancel();
            // ResetMouth can start another clip or transfer this source synchronously.
            if (playingReport != null || !isActiveAndEnabled || !source.isActiveAndEnabled ||
                source.resource != previous || (previous != null && source.isPlaying)) return false;
            source.loop = false;
            source.clip = clip;
            receipt = clipReceipt;
            mouth = CreateOutput();
            playingReport = report;
            playingClip = clip;
            source.timeSamples = firstSample;
            source.Play();
            return true;
        }

        public bool SwitchReceipt(TextAsset clipReceipt)
        {
            if (playingClip == null || source.clip != playingClip || !TryRead(clipReceipt, playingClip, out var report))
                return false;
            receipt = clipReceipt;
            playingReport = report;
            ClearPose();
            mouth?.ResetMouth();
            return true;
        }

        private bool TryRead(TextAsset asset, AudioClip clip, out RecordedSpeechReceipt report)
        {
            if (RecordedSpeechReceipt.TryRead(asset, clip, out report, out string error))
                return true;
            Debug.LogError(error, this);
            return false;
        }

        public void Cancel()
        {
            explicitCommand = true;
            if (playingReport == null) return;
            if (source != null && playingClip != null && source.clip == playingClip)
                source.Stop();
            Release();
        }

        private void Release()
        {
            // Detach before calling user code. A nested Play owns its own output.
            var released = source != null && playingClip != null && source.clip == playingClip ? mouth : null;
            playingClip = null;
            playingReport = null;
            mouth = null;
            ClearPose();
            released?.ResetMouth();
        }

        protected virtual void OnDisable() => Cancel();

        protected virtual void LateUpdate()
        {
            if (playingReport == null) return;
            if (playingClip != null && source.clip == playingClip && source.isPlaying)
                PresentAt(source.timeSamples);
            else
                Release();
        }

        private void ClearPose()
        {
            MouthOpen = RawRms = 0;
            CurrentPrediction = null;
        }

        public void PresentAt(int sample)
        {
            if (playingReport == null) return;
            if (playingClip == null || source.clip != playingClip)
            {
                Release();
                return;
            }
            if (sample < 0 || sample >= playingClip.samples)
            {
                ClearPose();
                mouth?.ResetMouth();
                return;
            }
            var cue = SpeechAnimationStreamBuffer.CueAt(
                playingReport.animation_receipts, playingReport.animation_receipts.Length - 1, sample);
            CurrentPrediction = SpeechAnimationStreamBuffer.CueAt(
                playingReport.predictions, playingReport.predictions?.Length ?? 0, sample);
            RawRms = cue?.raw_rms ?? 0;
            MouthOpen = cue?.activity == "active" ? cue.mouth_open : 0;
            mouth?.Apply(animateMouth ? MouthOpen : 0, animateMouth ? CurrentPrediction : null,
                sample, playingClip.frequency);
        }
    }
}
