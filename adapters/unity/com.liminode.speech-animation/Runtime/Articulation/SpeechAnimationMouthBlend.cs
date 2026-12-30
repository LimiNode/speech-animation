using System;
using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    // Pose 0 is jaw fallback; -1 clears every pose immediately.
    public sealed class SpeechAnimationMouthBlend
    {
        private readonly float[] from, weights;
        private int target = -1;
        private float targetVowel, targetJaw;
        private long startedAt, lastSample;

        public SpeechAnimationMouthBlend(int poseCount)
        {
            from = new float[poseCount];
            weights = new float[poseCount];
        }

        public float this[int pose] => weights[pose];

        public void Update(int pose, float vowel, float jaw, long sample, int rate) =>
            Update(pose, vowel, jaw, sample, rate, 0.040f);

        public void Update(int pose, float vowel, float jaw, long sample, int rate, float transitionSeconds)
        {
            if (pose < 0 || sample < 0 || rate <= 0)
            {
                if (target >= 0)
                    Array.Clear(weights, 0, weights.Length);
                target = -1;
                return;
            }

            if (target < 0 || sample < lastSample)
            {
                target = pose;
                targetVowel = vowel;
                targetJaw = jaw;
                for (int i = 0; i < from.Length; i++)
                    from[i] = TargetWeight(i);
                startedAt = sample;
            }

            float progress = transitionSeconds > 0
                ? Mathf.Clamp01((sample - startedAt) / (rate * transitionSeconds)) : 1;
            for (int i = 0; i < weights.Length; i++)
                weights[i] = Mathf.Lerp(from[i], TargetWeight(i), progress);

            if (pose != target || vowel != targetVowel || jaw != targetJaw)
            {
                Array.Copy(weights, from, weights.Length);
                target = pose;
                targetVowel = vowel;
                targetJaw = jaw;
                startedAt = sample;
            }
            lastSample = sample;
        }

        private float TargetWeight(int pose) =>
            pose == 0 ? targetJaw : (pose == target ? targetVowel : 0);
    }
}
