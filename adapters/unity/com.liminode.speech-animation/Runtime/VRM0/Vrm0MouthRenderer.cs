using System;
using UnityEngine;
using VRM;

namespace LimiNode.SpeechAnimation.VRM0
{
    public sealed class Vrm0MouthRenderer : ISpeechMouthOutput
    {
        private static readonly string[] VowelNames = { "A", "I", "U", "E", "O" };
        private static readonly BlendShapeKey[] Vowels =
        {
            BlendShapeKey.CreateFromPreset(BlendShapePreset.A),
            BlendShapeKey.CreateFromPreset(BlendShapePreset.I),
            BlendShapeKey.CreateFromPreset(BlendShapePreset.U),
            BlendShapeKey.CreateFromPreset(BlendShapePreset.E),
            BlendShapeKey.CreateFromPreset(BlendShapePreset.O),
        };

        private readonly SkinnedMeshRenderer face;
        private readonly VRMBlendShapeProxy blendShapes;
        private readonly SpeechAnimationArticulationProfile profile;
        private const int FvSlot = 6;
        private readonly SpeechAnimationMouthBlend mouthBlend = new(FvSlot + 1);
        private readonly int jawIndex;
        private readonly int funnelIndex;
        private readonly int lowerLipRollIndex;
        private readonly bool vowelsAvailable;

        public string ActiveViseme { get; private set; }

        public Vrm0MouthRenderer(SkinnedMeshRenderer face, VRMBlendShapeProxy blendShapes,
            SpeechAnimationArticulationProfile profile = null)
        {
            this.face = face;
            this.blendShapes = blendShapes;
            this.profile = profile ?? new SpeechAnimationArticulationProfile();
            jawIndex = face != null && face.sharedMesh != null ? face.sharedMesh.GetBlendShapeIndex("jawOpen") : -1;
            funnelIndex = face != null && face.sharedMesh != null ? face.sharedMesh.GetBlendShapeIndex("mouthFunnel") : -1;
            lowerLipRollIndex = face != null && face.sharedMesh != null
                ? face.sharedMesh.GetBlendShapeIndex("mouthRollLower") : -1;
            vowelsAvailable = blendShapes != null && blendShapes.BlendShapeAvatar != null &&
                Array.TrueForAll(Vowels, key => blendShapes.BlendShapeAvatar.GetClip(key)?.Values.Length > 0);
        }

        public bool HasJaw => jawIndex >= 0;
        public bool HasVowels => vowelsAvailable;

        public void Apply(float mouthOpen, SpeechAnimationStreamRecord prediction,
            long mediaSample = -1, int sampleRate = 0)
        {
            bool fv = prediction?.viseme == "FV" && lowerLipRollIndex >= 0 &&
                      prediction.confidence > 0 && prediction.confidence >= profile.confidenceThreshold &&
                      prediction.confidence <= 1;
            var target = profile.TargetWeights((prediction?.viseme == "FV" ? fv : vowelsAvailable) ? prediction : null);
            int shape = mouthOpen <= 0 || prediction?.viseme == "Closed" ? -1 :
                fv ? FvSlot : target.vowel > 0 ? Array.IndexOf(VowelNames, prediction.viseme) + 1 : 0;
            mouthBlend.Update(shape, fv ? profile.fvLowerLipRoll : target.vowel,
                target.jaw, mediaSample, sampleRate, profile.transitionSeconds);
            ActiveViseme = null;
            float peak = mouthOpen * mouthBlend[FvSlot];
            if (peak > 0) ActiveViseme = "FV";
            if (vowelsAvailable)
            {
                for (int i = 0; i < Vowels.Length; i++)
                {
                    float weight = mouthOpen * mouthBlend[i + 1];
                    blendShapes.AccumulateValue(Vowels[i], weight);
                    if (weight > peak)
                    {
                        ActiveViseme = VowelNames[i];
                        peak = weight;
                    }
                }
                blendShapes.Apply();
            }
            if (face != null && jawIndex >= 0)
                face.SetBlendShapeWeight(jawIndex, 100 * mouthOpen * mouthBlend[0]);
            if (face != null && funnelIndex >= 0)
                face.SetBlendShapeWeight(funnelIndex, profile.uVowel > 0
                    ? 100 * mouthOpen * mouthBlend[3] * (profile.uFunnel / profile.uVowel) : 0);
            if (face != null && lowerLipRollIndex >= 0)
                face.SetBlendShapeWeight(lowerLipRollIndex, 100 * mouthOpen * mouthBlend[FvSlot]);
        }

        public void ResetMouth() => Apply(0, null);
    }
}
