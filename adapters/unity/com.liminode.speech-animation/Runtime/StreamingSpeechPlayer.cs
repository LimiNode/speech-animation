using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    [RequireComponent(typeof(AudioSource))]
    public class StreamingSpeechPlayer : MonoBehaviour
    {
        [SerializeField] private SpeechMouthOutput output;
        [SerializeField] private bool animateMouth = true;
        private AudioSource source;
        private AudioClip clip;
        private ISpeechMouthOutput sink;
        private SpeechAnimationStreamBuffer request;
        private UnityEngine.Audio.AudioResource initialResource;

        public bool AnimateMouth { get => animateMouth; set => animateMouth = value; }
        public long LastPlayedSample { get; private set; } = -1;
        public bool PlayedPcmBeforeEnd { get; private set; }
        public string ActiveViseme => sink?.ActiveViseme;
        public string EndState { get; private set; }

        // Call on the main thread. The returned buffer is the producer's request
        // handle: a late callback cannot write into the next utterance.
        public SpeechAnimationStreamBuffer Begin(ISpeechMouthOutput target = null)
        {
            Cancel();
            source = GetComponent<AudioSource>();
            initialResource = source.resource;
            sink = target ?? (output != null ? output : GetComponent<ISpeechMouthOutput>());
            EndState = null;
            LastPlayedSample = -1;
            PlayedPcmBeforeEnd = false;
            var handle = request = new SpeechAnimationStreamBuffer();
            if (SourceConflict) Finish("error");
            return handle;
        }

        // Before the first PCM we only have a reservation on an idle source.
        // Losing it also loses permission to reset the next owner's pose.
        private bool SourceConflict => clip == null
            ? source.resource != initialResource || (initialResource != null && source.isPlaying)
            : source.clip != clip;

        private void LateUpdate()
        {
            if (request == null) return;
            if (SourceConflict) { Finish("error"); return; }
            string end = request.EndState;
            if (end == "cancelled" || end == "error") { Finish(end); return; }
            if (clip == null)
            {
                if (!request.HasPcm)
                {
                    if (end == "completed") Finish(end);
                    return;
                }
                int rate = request.SampleRate;
                // A fixed ten-minute output budget includes time spent in underrun.
                clip = AudioClip.Create("Speech PCM", rate * 600, 1, rate, true, request.ReadPcm);
                source.playOnAwake = false;
                source.loop = false;
                source.pitch = 1;
                source.spatialBlend = 0;
                source.clip = clip;
                source.Play();
                return;
            }
            int cursor = source.timeSamples;
            if (request.ShouldStop(cursor)) { Finish("completed"); return; }
            if (!source.isPlaying) { Finish("error"); return; }
            long media = request.MediaSampleAt(cursor);
            if (media >= 0 && cursor > 0)
            {
                LastPlayedSample = media;
                PlayedPcmBeforeEnd |= end == null;
            }
            sink?.Apply(animateMouth ? request.MouthAtMediaSample(media) : 0,
                animateMouth ? request.PredictionAt(media) : null, media, request.SampleRate);
        }

        public void Cancel() => Finish("cancelled");
        private void OnDisable() => Cancel();

        private void Finish(string end)
        {
            if (request == null) return;
            var released = SourceConflict ? null : sink;
            sink = null;
            request = null;
            initialResource = null;
            EndState = end;
            if (clip != null)
            {
                if (source.clip == clip) { source.Stop(); source.clip = null; }
                Destroy(clip);
                clip = null;
            }
            released?.ResetMouth();
        }
    }
}
