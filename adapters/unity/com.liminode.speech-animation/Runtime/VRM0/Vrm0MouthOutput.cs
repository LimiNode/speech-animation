using UnityEngine;
using VRM;

namespace LimiNode.SpeechAnimation.VRM0
{
    public sealed class Vrm0MouthOutput : SpeechMouthOutput
    {
        [SerializeField] private SkinnedMeshRenderer face;
        [SerializeField] private VRMBlendShapeProxy blendShapes;
        [SerializeField] private SpeechAnimationArticulationProfile articulationProfile = new();
        private Vrm0MouthRenderer rendererState;

        public override string ActiveViseme => rendererState?.ActiveViseme;

        public override void Apply(float mouthOpen, SpeechAnimationStreamRecord prediction, long mediaSample, int sampleRate)
        {
            if (!isActiveAndEnabled) return;
            rendererState ??= new Vrm0MouthRenderer(face, blendShapes, articulationProfile);
            rendererState.Apply(mouthOpen, prediction, mediaSample, sampleRate);
        }

        public override void ResetMouth() => rendererState?.ResetMouth();

        private void OnDisable()
        {
            ResetMouth();
            rendererState = null;
        }
    }
}
