using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    public interface ISpeechMouthOutput
    {
        string ActiveViseme { get; }
        void Apply(float mouthOpen, SpeechAnimationStreamRecord prediction, long mediaSample, int sampleRate);
        void ResetMouth();
    }

    // Serializable Inspector target for recorded and streaming playback.
    public abstract class SpeechMouthOutput : MonoBehaviour, ISpeechMouthOutput
    {
        public abstract string ActiveViseme { get; }
        public abstract void Apply(float mouthOpen, SpeechAnimationStreamRecord prediction, long mediaSample, int sampleRate);
        public abstract void ResetMouth();
    }
}
