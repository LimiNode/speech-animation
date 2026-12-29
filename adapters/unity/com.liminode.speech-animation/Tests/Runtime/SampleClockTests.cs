using NUnit.Framework;

namespace LimiNode.SpeechAnimation.Tests
{
public sealed class SampleClockTests
{
    [Test]
    public void MouthBlendKeepsArticulationAcrossShapeChangesAndCutsOnClosure()
    {
        const int rate = 24000;
        const int jaw = 0, i = 1, e = 2;
        var blend = new SpeechAnimationMouthBlend(3);
        blend.Update(jaw, 0, 1, 11520, rate);  // 480 ms, before the I in the fixture.
        blend.Update(i, 0.85f, 0.18f, 12960, rate); // 540 ms, starts at the old pose.
        Assert.That(blend[jaw], Is.EqualTo(1));
        Assert.That(blend[i], Is.Zero);
        blend.Update(i, 0.85f, 0.18f, 12960, rate);
        Assert.That(blend[jaw], Is.EqualTo(1), "A stationary cursor cannot advance the blend.");
        blend.Update(i, 0.85f, 0.18f, 13440, rate); // 560 ms, half-way through the transition.
        Assert.That(blend[jaw], Is.EqualTo(0.59f).Within(1e-6f));
        Assert.That(blend[i], Is.EqualTo(0.425f).Within(1e-6f));
        blend.Update(e, 0.80f, 0.18f, 13440, rate); // Retarget from the current mix.
        Assert.That(blend[jaw], Is.EqualTo(0.59f).Within(1e-6f));
        Assert.That(blend[i], Is.EqualTo(0.425f).Within(1e-6f));
        Assert.That(blend[e], Is.Zero);
        blend.Update(e, 0.80f, 0.18f, 13920, rate);
        Assert.That(blend[jaw], Is.EqualTo(0.385f).Within(1e-6f));
        Assert.That(blend[i], Is.EqualTo(0.2125f).Within(1e-6f));
        Assert.That(blend[e], Is.EqualTo(0.40f).Within(1e-6f));
        blend.Update(e, 0.80f, 0.18f, 14400, rate);
        Assert.That(blend[e], Is.EqualTo(0.80f).Within(1e-6f));
        blend.Update(jaw, 0, 1, 14640, rate);
        blend.Update(-1, 0, 0, 14880, rate);
        Assert.That(blend[jaw] + blend[i] + blend[e], Is.Zero);
        blend.Update(i, 0.85f, 0.18f, 15120, rate);
        Assert.That(blend[i], Is.EqualTo(0.85f).Within(1e-6f));
        Assert.That(blend[jaw], Is.EqualTo(0.18f).Within(1e-6f));
    }

    [TestCase("I", 0.65f, 0.85f, 0.18f)]
    [TestCase("I", 0.48f, 0.85f, 0.18f)]
    [TestCase("E", 0.4875f, 0.80f, 0.18f)]
    [TestCase("E", 0.20f, 0, 1)]
    [TestCase("U", 0.65f, 0.85f, 0.12f)]
    [TestCase("U", 0.20f, 0, 1)]
    [TestCase("A", 0.65f, 0.65f, 0.35f)]
    [TestCase("A", 0.50f, 0.65f, 0.35f)]
    [TestCase("O", 0.90f, 0.65f, 0.35f)]
    [TestCase("FV", 0.65f, 0, 0.18f)]
    public void FrontVowelCalibrationDoesNotTurnUncertaintyIntoAperture(
        string shape, float confidence, float vowel, float jaw)
    {
        var actual = new SpeechAnimationArticulationProfile().TargetWeights(
            new SpeechAnimationStreamRecord { viseme = shape, confidence = confidence });
        Assert.That(actual.vowel, Is.EqualTo(vowel).Within(1e-6f));
        Assert.That(actual.jaw, Is.EqualTo(jaw).Within(1e-6f));
    }

    [TestCase(0.020f, 0.75f)]
    [TestCase(0.040f, 0.375f)]
    public void ShortCueReachesMoreOfTheTargetWithAShorterTransition(float seconds, float expected)
    {
        const int rate = 48000;
        var blend = new SpeechAnimationMouthBlend(2);
        blend.Update(0, 0, 1, 0, rate, seconds);
        blend.Update(1, 1, 0, 480, rate, seconds);
        blend.Update(1, 1, 0, 1200, rate, seconds);
        Assert.That(blend[1], Is.EqualTo(expected).Within(1e-6f));
    }

    [Test]
    public void ArticulationProfileIsConfigurableWithoutChangingPredictionConfidence()
    {
        var profile = new SpeechAnimationArticulationProfile {
            confidenceThreshold = 0.4f,
            iVowel = 0.92f,
            iJaw = 0.11f,
        };
        var actual = profile.TargetWeights(
            new SpeechAnimationStreamRecord { viseme = "I", confidence = 0.65f });
        Assert.That(actual.vowel, Is.EqualTo(0.92f).Within(1e-6f));
        Assert.That(actual.jaw, Is.EqualTo(0.11f).Within(1e-6f));

        actual = profile.TargetWeights(
            new SpeechAnimationStreamRecord { viseme = "I", confidence = float.NaN });
        Assert.That(actual.vowel, Is.Zero);
        Assert.That(actual.jaw, Is.EqualTo(1).Within(1e-6f));
    }

    [Test]
    public void SilenceOverridesMouthAndPredictionCapacityCoversTheWholeCueBudget()
    {
        const int hops = 4100;
        var buffer = new SpeechAnimationStreamBuffer(16, hops);
        Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
            kind = "begin", request_id = 1, schema_version = 1, channels = 1, sample_rate = 24000
        }), Is.True);
        for (int i = 0; i < hops; ++i)
        {
            long first = i * 240L;
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "audio_span", request_id = 1, sample_rate = 24000,
                input_first_sample = first, output_first_sample = first,
                input_sample_count = 240, output_sample_count = 240,
                activity = i == 0 ? "silence" : "active", mouth_open = 0.75f
            }), Is.True);
            Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord {
                kind = "viseme", request_id = 1, sample_rate = 24000, viseme = "A",
                evidence = "predicted_pronunciation", confidence = 0.5f,
                output_first_sample = first, output_sample_count = 240
            }), Is.True);
        }
        Assert.That(buffer.MouthAtMediaSample(239), Is.Zero);
        Assert.That(buffer.MouthAtMediaSample(240), Is.EqualTo(0.75f));
        Assert.That(buffer.PredictionAt(hops * 240L - 1).viseme, Is.EqualTo("A"));
    }

    [TestCase(24000)]
    [TestCase(48000)]
    public void UnderrunDoesNotAdvanceTheMediaCursor(int rate)
    {
        var buffer = new SpeechAnimationStreamBuffer(4, 4);
        Assert.That(buffer.TryAccept(new SpeechAnimationStreamRecord { kind = "begin", request_id = 1,
            schema_version = 1, channels = 1, sample_rate = rate }), Is.True);
        SpeechAnimationStreamRecord Pcm(int start) => new SpeechAnimationStreamRecord { kind = "pcm",
            request_id = 1, first_sample = start, sample_rate = rate, sample_count = 2,
            PcmBytes = new byte[] { 0, 64, 0, 64 } };
        Assert.That(buffer.TryAccept(Pcm(0)), Is.True);
        var output = new float[4];
        buffer.ReadPcm(output);
        Assert.That(output, Is.EqualTo(new[] { 0.5f, 0.5f, 0f, 0f }));
        Assert.That(buffer.MediaSampleAt(3), Is.EqualTo(-1));
        Assert.That(buffer.TryAccept(Pcm(3)), Is.False);
        Assert.That(buffer.TryAccept(Pcm(2)), Is.True);
        buffer.ReadPcm(output);
        Assert.That(buffer.MediaSampleAt(4), Is.EqualTo(2));
    }
}
}
