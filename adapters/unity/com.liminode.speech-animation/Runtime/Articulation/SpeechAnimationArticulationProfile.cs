using System;
using UnityEngine;

namespace LimiNode.SpeechAnimation
{
    [Serializable]
    public sealed class SpeechAnimationArticulationProfile
    {
        [Min(0.01f)] public float transitionSeconds = 0.040f;
        [Range(0, 1)] public float confidenceThreshold = 0.45f;

        [Range(0, 1)] public float aVowel = 0.65f;
        [Range(0, 1)] public float aJaw = 0.35f;
        [Range(0, 1)] public float oVowel = 0.65f;
        [Range(0, 1)] public float oJaw = 0.35f;
        [Range(0, 1)] public float iVowel = 0.85f;
        [Range(0, 1)] public float iJaw = 0.18f;
        [Range(0, 1)] public float eVowel = 0.80f;
        [Range(0, 1)] public float eJaw = 0.18f;
        [Range(0, 1)] public float uVowel = 0.85f;
        [Range(0, 1)] public float uJaw = 0.12f;
        [Range(0, 1)] public float uFunnel = 0.35f;
        [Range(0, 1)] public float fvJaw = 0.18f;
        [Range(0, 1)] public float fvLowerLipRoll = 0.50f;

        public (float vowel, float jaw) TargetWeights(SpeechAnimationStreamRecord prediction)
        {
            if (!(prediction?.confidence > 0) || prediction.confidence < confidenceThreshold ||
                prediction.confidence > 1)
                return (0, 1);
            return prediction.viseme switch
            {
                "I" => (iVowel, iJaw),
                "E" => (eVowel, eJaw),
                "U" => (uVowel, uJaw),
                "A" => (aVowel, aJaw),
                "O" => (oVowel, oJaw),
                "FV" => (0, fvJaw),
                _ => (0, 1),
            };
        }
    }
}
