#include <speech_animation/predictive.hpp>
#include <speech_animation/analyzer.hpp>
#include <speech_animation/spelling.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace speech_animation;

static void check(bool condition, const char* expression, int line) {
    if (!condition) {
        throw std::runtime_error("CHECK failed at line " + std::to_string(line) +
                                 ": " + expression);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

static std::vector<PredictedVisemeSpec> sequence() {
    return {
        {{Viseme::Closed, 0.9F, AnimationEvidence::PredictedPronunciation}, 1.0F},
        {{Viseme::A, 0.8F, AnimationEvidence::PredictedPronunciation}, 2.0F},
        {{Viseme::FV, 0.7F, AnimationEvidence::PredictedPronunciation}, 1.0F},
        {{Viseme::O, 0.6F, AnimationEvidence::PredictedPronunciation}, 2.0F},
    };
}

static void check_cue(const PredictedVisemeCue& cue,
                      std::uint64_t begin,
                      std::uint32_t count,
                      Viseme value) {
    CHECK(cue.sample_begin == begin);
    CHECK(cue.sample_count == count);
    CHECK(cue.estimate.value == value);
    CHECK(cue.estimate.evidence == AnimationEvidence::PredictedPronunciation);
}

static void check_same_cues(const std::vector<PredictedVisemeCue>& left,
                            const std::vector<PredictedVisemeCue>& right) {
    CHECK(left.size() == right.size());
    for (std::size_t index = 0; index < left.size(); ++index) {
        CHECK(left[index].sample_begin == right[index].sample_begin);
        CHECK(left[index].sample_count == right[index].sample_count);
        CHECK(left[index].estimate.value == right[index].estimate.value);
        CHECK(left[index].estimate.confidence == right[index].estimate.confidence);
        CHECK(left[index].estimate.evidence == right[index].estimate.evidence);
    }
}

// A sustained A, a quiet active consonant and a second energy rise. The
// activity pattern stays identical while the second nucleus moves.
static std::vector<PredictedVisemeCue> two_nuclei(unsigned leading_ms, unsigned second_rise_ms,
                                                  bool insert_impulse = false) {
    constexpr unsigned rate = 24000, hop = 240;
    constexpr std::uint64_t base = (1ULL << 54); // Do not convert absolute samples to float.
    const auto units = PronunciationVisemeMapper::map_sequence({{"a"}, {"f"}, {"o"}});
    OnlinePredictiveVisemePlanner planner({1920, 3}); // 80 ms nominal per unit
    planner.begin(77, rate, base, units);
    std::vector<PredictedVisemeCue> result;
    for (unsigned ms = 0; ms < leading_ms + 420; ms += 10) {
        const bool active = ms >= leading_ms;
        const unsigned relative = active ? ms - leading_ms : 0;
        const float rms = !active ? 0.0002F : relative < 150 ? 0.08F :
                          insert_impulse && relative == 200 ? 0.40F :
                          relative < second_rise_ms ? 0.018F : 0.07F;
        const auto first = base + ms * 24;
        if (auto cue = planner.observe_acoustic_hop(77, first, hop,
                active ? SpeechActivity::Active : SpeechActivity::Silence, rms)) {
            CHECK(active);
            CHECK(cue->sample_begin == first && cue->sample_count == hop);
            CHECK(cue->estimate.evidence == AnimationEvidence::PredictedPronunciation);
            CHECK(cue->estimate.confidence == 1.0F);
            CHECK(planner.published_sample_end() == first + hop);
            cue->sample_begin -= base + leading_ms * 24; // Compare speech-relative timing.
            result.push_back(*cue);
        }
        CHECK(planner.observed_sample_end() == first + hop);
    }
    CHECK(planner.complete(77).empty());
    return result;
}

static void test_acoustic_hops() {
    auto earlier = two_nuclei(0, 200);
    auto later = two_nuclei(0, 240);
    check_same_cues(two_nuclei(300, 240), later);
    check_same_cues(two_nuclei(0, 240, true), later); // A burst alone is not a nucleus.
    CHECK(earlier.size() > 26 && later.size() > 26);
    for (unsigned i = 0; i < 20; ++i)
        CHECK(earlier[i].estimate.value == later[i].estimate.value);
    CHECK(earlier[23].estimate.value == Viseme::O);
    CHECK(later[23].estimate.value == Viseme::FV);
    CHECK(later[26].estimate.value == Viseme::O); // Nominal plan ended at 240 ms.

    auto units = PronunciationVisemeMapper::map_sequence({{"a"}, {"sil"}, {"p"}, {"o"}});
    CHECK(units[1].separator == PronunciationBreak::Word &&
          units[2].separator == PronunciationBreak::None);
    OnlinePredictiveVisemePlanner planner({80, 16});
    planner.begin(3, 1000, 0, units);
    for (unsigned t = 0; t < 50; t += 10) {
        auto cue = planner.observe_acoustic_hop(3, t, 10, SpeechActivity::Active, 0.03F);
        CHECK(cue && cue->estimate.value == Viseme::A);
    }
    for (unsigned t = 50; t < 350; t += 10)
        CHECK(!planner.observe_acoustic_hop(3, t, 10, SpeechActivity::Silence, 0.0002F));
    CHECK(planner.published_sample_end() == 50);
    auto closure = planner.observe_acoustic_hop(3, 350, 7, SpeechActivity::Active, 0.02F);
    CHECK(closure.has_value());
    check_cue(*closure, 350, 7, Viseme::Closed); // Real break consumed sil, not the following p.
    CHECK(closure->estimate.confidence == units[2].estimate.confidence);
    bool mixed = false;
    try { (void)planner.observe_samples(3, 357, 10); } catch (const std::logic_error&) { mixed = true; }
    CHECK(mixed);
    for (const float rms : {-0.2F, 1.1F, std::numeric_limits<float>::quiet_NaN()}) {
        bool rejected = false;
        try { (void)planner.observe_acoustic_hop(3, 357, 10, SpeechActivity::Active, rms); }
        catch (const std::invalid_argument&) { rejected = true; }
        CHECK(rejected);
        CHECK(planner.observed_sample_end() == 357);
    }
    planner.cancel(3);
    bool late = false;
    try { (void)planner.observe_acoustic_hop(3, 357, 10, SpeechActivity::Active, 0.02F); }
    catch (const std::logic_error&) { late = true; }
    CHECK(late && planner.complete(3).empty());
    planner.reset();
    planner.begin(4, 1000, 0, units);
    CHECK(planner.observe_samples(4, 0, 80).size() == 1);
    mixed = false;
    try { (void)planner.observe_acoustic_hop(4, 80, 10, SpeechActivity::Active, 0.02F); }
    catch (const std::logic_error&) { mixed = true; }
    CHECK(mixed);

    // Text spaces/punctuation are not predicted bilabials during voiced PCM.
    // Leading/trailing punctuation costs no active samples; actual p remains.
    auto separated = PronunciationVisemeMapper::map_sequence({
        {"sil"}, {"a"}, {"sil"}, {"sp"}, {"p"}, {"sil"}, {"o"}, {"pau"}});
    auto spoken = PronunciationVisemeMapper::map_sequence({{"a"}, {"p"}, {"o"}});
    OnlinePredictiveVisemePlanner plain({80, 16}), punctuated({80, 16});
    plain.begin(5, 1000, 0, spoken);
    punctuated.begin(5, 1000, 0, separated);
    bool saw_p = false, saw_tail_fallback = false;
    for (unsigned t = 0; t < 550; t += 10) {
        const float level = t < 400 ? 0.06F : 0.02F;
        auto reference = plain.observe_acoustic_hop(5, t, 10, SpeechActivity::Active, level);
        auto cue = punctuated.observe_acoustic_hop(5, t, 10, SpeechActivity::Active, level);
        CHECK(bool(cue) == bool(reference));
        if (!cue) { saw_tail_fallback = true; continue; }
        CHECK(cue->estimate.value == reference->estimate.value);
        CHECK(cue->estimate.confidence == reference->estimate.confidence);
        saw_p = saw_p || cue->estimate.value == Viseme::Closed;
    }
    CHECK(saw_p && saw_tail_fallback);
}

static void test_final_vowel_sustain() {
    constexpr unsigned rate = 24000, hop = 240;
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        const bool fades = scenario >= 2;
        std::vector<PronunciationUnit> units(scenario % 2 ? 10 : 1, {"a", 0.65F, 1.3F});
        units.push_back({"pau"});
        OnlinePredictiveVisemePlanner planner({1800, 16});
        planner.begin(1, rate, 0, PronunciationVisemeMapper::map_sequence(units));
        for (unsigned ms = 0; ms < 3300; ms += 10) {
            const auto first = ms * 24;
            const bool silent = ms < 250 || ms >= 3270;
            const auto activity = silent ? SpeechActivity::Silence : SpeechActivity::Active;
            // A level or gradually fading vowel, then an abrupt drop on an
            // otherwise active hop. Only the drop should release the A.
            const float rms = silent ? 0.0F : ms >= 3250 ? 0.010F :
                fades ? 0.092F - 0.070F * (ms - 250) / 3000.0F : 0.092F;
            const auto cue = planner.observe_acoustic_hop(1, first, hop, activity, rms);
            if (ms < 250 || ms >= 3250 || (scenario % 2 && ms == 250)) {
                CHECK(!cue);
            } else {
                CHECK(cue.has_value());
                check_cue(*cue, first, hop, Viseme::A);
                CHECK(cue->estimate.confidence == 0.65F);
            }
        }
        CHECK(planner.published_sample_end() == 3250 * 24);
        CHECK(planner.complete(1).empty());
    }

    // An established terminal vowel cannot resume across a true pause.
    OnlinePredictiveVisemePlanner planner({1800, 1});
    planner.begin(2, rate, 0, PronunciationVisemeMapper::map_sequence({{"a"}}));
    for (unsigned ms = 0; ms < 350; ms += 10) {
        const auto cue = planner.observe_acoustic_hop(2, ms * 24, hop,
            ms == 300 ? SpeechActivity::Silence : SpeechActivity::Active, 0.05F);
        CHECK(bool(cue) == (ms < 300));
    }

    // A flat envelope is not enough to hold a vowel while another articulation
    // is still expected, or to reuse a nucleus through an intervening consonant.
    OnlinePredictiveVisemePlanner intervening({1800, 3});
    intervening.begin(3, rate, 0, PronunciationVisemeMapper::map_sequence({{"a"}, {"b"}, {"a"}}));
    bool saw_closure = false;
    for (unsigned ms = 0; ms < 1000; ms += 10) {
        const auto cue = intervening.observe_acoustic_hop(3, ms * 24, hop, SpeechActivity::Active, 0.05F);
        saw_closure |= cue && cue->estimate.value == Viseme::Closed;
        if (ms >= 400) CHECK(!cue);
    }
    CHECK(saw_closure);
}

static void test_repeated_vowels_reacquire_without_filling_pauses() {
    constexpr unsigned rate = 24000, hop = 240;
    for (const char* symbol : {"i", "u", "e"}) {
        auto units = PronunciationVisemeMapper::map_sequence({
            {"pau"}, {symbol, 0.65F}, {symbol, 0.55F}, {symbol, 0.60F}, {"pau"}});
        OnlinePredictiveVisemePlanner planner({1800, 5});
        planner.begin(4, rate, 0, units);
        for (unsigned ms = 0; ms < 1500; ms += 10) {
            const bool spoken = (ms >= 100 && ms < 400) || (ms >= 600 && ms < 900) ||
                                (ms >= 1100 && ms < 1400);
            const bool impulse = ms == 500;
            auto cue = planner.observe_acoustic_hop(4, ms * 24, hop,
                spoken || impulse ? SpeechActivity::Active : SpeechActivity::Silence,
                spoken ? 0.08F : impulse ? 0.20F : 0.0F);
            const bool expected = (ms >= 110 && ms < 400) || (ms >= 610 && ms < 900) ||
                                  (ms >= 1110 && ms < 1400);
            CHECK(bool(cue) == expected);
            if (cue) {
                CHECK(cue->estimate.value == units[1].estimate.value);
                CHECK(cue->estimate.evidence == AnimationEvidence::PredictedPronunciation);
                CHECK(cue->estimate.confidence == 0.55F);
                CHECK(cue->sample_begin == ms * 24 && cue->sample_count == hop);
            }
        }
        CHECK(planner.complete(4).empty());
        planner.reset();
        planner.begin(5, rate, 0, PronunciationVisemeMapper::map_sequence({{"a"}}));
        CHECK(planner.observe_acoustic_hop(5, 0, hop, SpeechActivity::Active, 0.08F).has_value());
        planner.cancel(5);
        bool rejected = false;
        try { (void)planner.observe_acoustic_hop(5, hop, hop, SpeechActivity::Active, 0.08F); }
        catch (const std::logic_error&) { rejected = true; }
        CHECK(rejected);
        // The break is not a vowel; a different spoken shape still prevents
        // the homogeneous-vowel path from swallowing real articulations.
        for (const char* middle : {"u", "b", "r"}) {
            auto mixed = PronunciationVisemeMapper::map_sequence({{"i"}, {"sp"}, {middle}, {"i"}});
            planner.reset();
            planner.begin(6, rate, 0, mixed);
            CHECK(planner.observe_acoustic_hop(6, 0, hop, SpeechActivity::Active, 0.08F).has_value());
            bool saw_middle = false;
            for (unsigned ms = 10; ms < 300; ms += 10) {
                const auto cue = planner.observe_acoustic_hop(
                    6, ms * 24, hop, SpeechActivity::Active, 0.08F);
                saw_middle |= cue && cue->estimate.value == mixed[2].estimate.value;
            }
            CHECK(saw_middle);
        }
    }
}

static void test_homogeneous_spelling_across_breaks() {
    constexpr unsigned rate = 48000, hop = 480;
    struct Example {
        const char* text;
        Viseme vowel;
        unsigned islands;
    };
    for (const auto& example : {Example{"I ... I.", Viseme::I, 2},
                                Example{"U ... U.", Viseme::U, 2},
                                Example{"Aaaa. Aaaa. Aaaa.", Viseme::A, 3}}) {
        auto units = pronunciation_from_spelling(example.text);
        OnlinePredictiveVisemePlanner planner({3600, 32});
        planner.begin(7, rate, 0, PronunciationVisemeMapper::map_sequence(units));
        for (unsigned ms = 0; ms < example.islands * 500; ms += 10) {
            const auto part = ms % 500;
            const bool spoken = part >= 100 && part < 400;
            const bool isolated_impulse = part == 450;
            const auto cue = planner.observe_acoustic_hop(
                7, ms * 48, hop,
                spoken || isolated_impulse ? SpeechActivity::Active : SpeechActivity::Silence,
                spoken ? 0.08F : isolated_impulse ? 0.20F : 0.0F);
            CHECK(bool(cue) == (spoken && part >= 110));
            if (cue) {
                check_cue(*cue, ms * 48, hop, example.vowel);
                CHECK(cue->estimate.confidence == 0.55F);
            }
        }
        CHECK(planner.complete(7).empty());
    }
}

static void test_acoustic_partition_invariance() {
    constexpr unsigned rate = 24000;
    std::vector<float> pcm(16007);
    for (unsigned i = 0; i < pcm.size(); ++i) {
        const float amplitude = i < 7200 || (i > 9800 && i < 12400) ? 0.0001F : 0.025F;
        pcm[i] = amplitude * static_cast<float>(std::sin(i * 0.054));
    }
    const auto run = [&](std::vector<unsigned> cuts, bool repeating = false) {
        SpeechAnimationAnalyzer analyzer;
        OnlinePredictiveVisemePlanner planner({1800, 8});
        planner.begin(1, rate, 0, repeating
            ? PronunciationVisemeMapper::map_sequence(pronunciation_from_spelling("I ... I."))
            : sequence());
        std::vector<PredictedVisemeCue> result;
        const auto accept = [&](const std::vector<SpeechAnimationSpan>& spans) {
            for (const auto& hop : spans) {
                if (auto cue = planner.observe_acoustic_hop(1, hop.sample_begin, hop.sample_count,
                                                            hop.activity, hop.raw_rms)) {
                    CHECK(hop.activity == SpeechActivity::Active && cue->sample_begin >= 7200);
                    result.push_back(*cue);
                }
            }
        };
        std::size_t index = 0;
        for (unsigned offset = 0; offset < pcm.size();) {
            const auto count = std::min(cuts[index++ % cuts.size()],
                                        static_cast<unsigned>(pcm.size()) - offset);
            accept(analyzer.feed({1, offset, rate, pcm.data() + offset, count}));
            offset += count;
        }
        accept(analyzer.flush());
        CHECK(planner.complete(1).empty() && !result.empty());
        return result;
    };
    auto reference = run({static_cast<unsigned>(pcm.size())});
    check_same_cues(run({111, 1, 1920, 19, 703}), reference);
    check_same_cues(run({1}), reference);
    auto repeating = run({static_cast<unsigned>(pcm.size())}, true);
    check_same_cues(run({111, 1, 1920, 19, 703}, true), repeating);
    check_same_cues(run({1}, true), repeating);
}

static void test_phrase_breaks_and_tempo() {
    const auto a_o = PronunciationVisemeMapper::map_sequence({{"a"}, {"pau"}, {"o"}});
    // The absolute gate stays active: only waveform contrast marks the break.
    // With no measured break, the same punctuation must not stall the sentence.
    for (bool with_valley : {false, true}) {
        OnlinePredictiveVisemePlanner planner({80, 8});
        planner.begin(1, 1000, 0, a_o);
        unsigned first_o = 1000;
        for (unsigned t = 0; t < 600; t += 10) {
            const float level = with_valley && t >= 140 && t < 350 ? 0.004F : 0.16F;
            auto cue = planner.observe_acoustic_hop(1, t, 10, SpeechActivity::Active, level);
            if (with_valley && t >= 180 && t < 350) CHECK(!cue);
            CHECK(!cue || cue->estimate.value != Viseme::Closed);
            if (cue && cue->estimate.value == Viseme::O) first_o = std::min(first_o, t);
        }
        CHECK(with_valley ? first_o == 350 : first_o < 400);
    }
    OnlinePredictiveVisemePlanner quiet({600, 1});
    quiet.begin(1, 1000, 0, PronunciationVisemeMapper::map_sequence({{"a"}}));
    unsigned quiet_resumed = 0;
    for (unsigned t = 0; t < 650; t += 10) {
        auto cue = quiet.observe_acoustic_hop(1, t, 10, SpeechActivity::Active,
                                             t < 100 ? 0.16F : 0.003F);
        if (t >= 140 && t < 350) CHECK(!cue);
        if (t >= 350 && cue && !quiet_resumed) quiet_resumed = t;
    }
    CHECK(quiet_resumed >= 350 && quiet_resumed <= 510);

    // The input AFTER the second matched nucleus is the same flat plateau.
    // Its next unit can move only from the cadence learned on the first pair.
    const auto following_vowel_gap = [](unsigned fall_ms, unsigned second_ms) {
        OnlinePredictiveVisemePlanner planner({80, 8});
        planner.begin(1, 1000, 0,
            PronunciationVisemeMapper::map_sequence({{"a"}, {"f"}, {"o"}, {"f"}, {"u"}}));
        unsigned first_o = 0;
        for (unsigned t = 0; t < 1000; t += 10) {
            auto cue = planner.observe_acoustic_hop(1, t, 10, SpeechActivity::Active,
                             t >= fall_ms && t < second_ms ? 0.025F : 0.12F);
            if (cue && cue->estimate.value == Viseme::O && !first_o) first_o = t;
            if (cue && cue->estimate.value == Viseme::U) {
                CHECK(first_o != 0 && first_o >= second_ms);
                return t - first_o;
            }
        }
        throw std::runtime_error("expected third vowel");
    };
    CHECK(following_vowel_gap(140, 210) >= following_vowel_gap(50, 110) + 40);
}

int main() {
    try {
        test_acoustic_hops();
        test_final_vowel_sustain();
        test_repeated_vowels_reacquire_without_filling_pauses();
        test_homogeneous_spelling_across_breaks();
        test_acoustic_partition_invariance();
        test_phrase_breaks_and_tempo();
        const OnlinePredictiveVisemePolicy policy{120, 16};

        // Full output appears incrementally, while the incomplete current
        // interval remains unpublished until it is fully observed.
        OnlinePredictiveVisemePlanner planner(policy);
        planner.begin(7, 48000, 1000, sequence());
        CHECK(planner.state() == OnlinePredictiveVisemeState::Active);
        auto first = planner.observe_samples(7, 1000, 480);
        CHECK(first.size() == 3);
        check_cue(first[0], 1000, 120, Viseme::Closed);
        check_cue(first[1], 1120, 240, Viseme::A);
        check_cue(first[2], 1360, 120, Viseme::FV);
        CHECK(planner.published_sample_end() == 1480);
        const auto pending = planner.observe_samples(7, 1480, 40);
        CHECK(pending.empty());
        const auto final = planner.complete(7);
        CHECK(final.size() == 1);
        check_cue(final[0], 1480, 40, Viseme::O);
        CHECK(planner.state() == OnlinePredictiveVisemeState::Completed);
        CHECK(planner.complete(7).empty());

        bool late_rejected = false;
        try {
            (void)planner.observe_samples(7, 1520, 1);
        } catch (const std::logic_error&) {
            late_rejected = true;
        }
        CHECK(late_rejected);

        // Final output is invariant under chunk partitioning.
        const auto cuts = std::vector<std::uint32_t>{80, 40, 160, 280, 120, 320};
        OnlinePredictiveVisemePlanner partitioned(policy);
        partitioned.begin(8, 48000, 1000, sequence());
        std::vector<PredictedVisemeCue> partitioned_cues;
        std::uint64_t position = 1000;
        for (const auto count : cuts) {
            auto batch = partitioned.observe_samples(8, position, count);
            partitioned_cues.insert(partitioned_cues.end(), batch.begin(), batch.end());
            position += count;
        }
        auto partitioned_tail = partitioned.complete(8);
        partitioned_cues.insert(partitioned_cues.end(),
                                 partitioned_tail.begin(), partitioned_tail.end());
        check_same_cues(partitioned_cues, {
            {1000, 120, {Viseme::Closed, 0.9F, AnimationEvidence::PredictedPronunciation}},
            {1120, 240, {Viseme::A, 0.8F, AnimationEvidence::PredictedPronunciation}},
            {1360, 120, {Viseme::FV, 0.7F, AnimationEvidence::PredictedPronunciation}},
            {1480, 240, {Viseme::O, 0.6F, AnimationEvidence::PredictedPronunciation}},
        });

        // The same PCM range must produce the same cues when delivered as a
        // single chunk, not only when compared with expected values.
        OnlinePredictiveVisemePlanner single_chunk(policy);
        single_chunk.begin(30, 48000, 1000, sequence());
        auto single_chunk_cues = single_chunk.observe_samples(30, 1000, 1000);
        auto single_chunk_tail = single_chunk.complete(30);
        single_chunk_cues.insert(single_chunk_cues.end(),
                                 single_chunk_tail.begin(),
                                 single_chunk_tail.end());
        check_same_cues(single_chunk_cues, partitioned_cues);

        // Pronunciation shorter than PCM leaves the rest uncovered for the
        // audio-reactive fallback; no invented prediction is emitted.
        OnlinePredictiveVisemePlanner short_pronunciation(policy);
        short_pronunciation.begin(9, 48000, 0, {
            {{Viseme::A, 1.0F, AnimationEvidence::PredictedPronunciation}, 1.0F},
        });
        const auto short_cues = short_pronunciation.observe_samples(9, 0, 1000);
        CHECK(short_cues.size() == 1);
        CHECK(short_pronunciation.observe_samples(9, 1000, 1000).empty());
        CHECK(short_pronunciation.complete(9).empty());

        // PCM shorter than pronunciation clips only the current observed
        // interval and drops units that were never reached.
        OnlinePredictiveVisemePlanner short_pcm(policy);
        short_pcm.begin(10, 48000, 5000, sequence());
        CHECK(short_pcm.observe_samples(10, 5000, 130).size() == 1);
        const auto short_pcm_tail = short_pcm.complete(10);
        CHECK(short_pcm_tail.size() == 1);
        check_cue(short_pcm_tail[0], 5120, 10, Viseme::A);

        // Out-of-order, duplicate, and overlapping ranges are rejected
        // without changing the observed frontier.
        OnlinePredictiveVisemePlanner malformed(policy);
        malformed.begin(11, 48000, 100, sequence());
        CHECK(malformed.observe_samples(11, 100, 120).size() == 1);
        const auto frontier = malformed.observed_sample_end();
        for (const auto bad_begin : {99ULL, 100ULL, 110ULL}) {
            bool rejected = false;
            try {
                (void)malformed.observe_samples(11, bad_begin, 10);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            CHECK(rejected);
            CHECK(malformed.observed_sample_end() == frontier);
        }

        // Lifecycle: cancellation is idempotent, reset permits a new request,
        // and complete/cancel before PCM produce no prediction cues.
        OnlinePredictiveVisemePlanner lifecycle(policy);
        lifecycle.begin(12, 48000, 1000, sequence());
        CHECK(lifecycle.complete(12).empty());
        CHECK(lifecycle.complete(12).empty());
        lifecycle.reset();
        lifecycle.begin(13, 48000, 2000, sequence());
        lifecycle.cancel(13);
        lifecycle.cancel(13);
        CHECK(lifecycle.state() == OnlinePredictiveVisemeState::Cancelled);
        CHECK(lifecycle.published_sample_end() == 2000);
        bool cancelled_late_rejected = false;
        try {
            (void)lifecycle.observe_samples(13, 2000, 1);
        } catch (const std::logic_error&) {
            cancelled_late_rejected = true;
        }
        CHECK(cancelled_late_rejected);
        lifecycle.reset();
        lifecycle.begin(14, 48000, 3000, sequence());
        CHECK(lifecycle.observe_samples(14, 3000, 120).size() == 1);

        // An old generation cannot reuse a matching sample offset after reset
        // and begin of a replacement utterance.
        OnlinePredictiveVisemePlanner fenced(policy);
        fenced.begin(20, 48000, 0, sequence());
        fenced.cancel(20);
        fenced.reset();
        fenced.begin(21, 48000, 0, sequence());
        for (const auto action : {0, 1}) {
            bool stale_rejected = false;
            try {
                if (action == 0) {
                    (void)fenced.observe_samples(20, 0, 120);
                } else {
                    fenced.cancel(20);
                }
            } catch (const std::invalid_argument&) {
                stale_rejected = true;
            }
            CHECK(stale_rejected);
            CHECK(fenced.state() == OnlinePredictiveVisemeState::Active);
            CHECK(fenced.observed_sample_end() == 0);
        }
        bool stale_complete_rejected = false;
        try {
            (void)fenced.complete(20);
        } catch (const std::invalid_argument&) {
            stale_complete_rejected = true;
        }
        CHECK(stale_complete_rejected);
        CHECK(fenced.state() == OnlinePredictiveVisemeState::Active);
        CHECK(fenced.observe_samples(21, 0, 120).size() == 1);

        // Invalid timing policy and sequence evidence are rejected before
        // begin mutates the state.
        bool invalid_policy = false;
        try {
            OnlinePredictiveVisemePlanner bad_policy({0, 16});
            (void)bad_policy;
        } catch (const std::invalid_argument&) {
            invalid_policy = true;
        }
        CHECK(!invalid_policy); // policy is validated when an utterance begins
        OnlinePredictiveVisemePlanner no_hint({0, 16});
        bool no_hint_rejected = false;
        try {
            no_hint.begin(15, 48000, 0, sequence());
        } catch (const std::invalid_argument&) {
            no_hint_rejected = true;
        }
        CHECK(no_hint_rejected);
        CHECK(no_hint.state() == OnlinePredictiveVisemeState::Idle);

        OnlinePredictiveVisemePlanner limited({120, 1});
        bool too_many_rejected = false;
        try {
            limited.begin(17, 48000, 0, sequence());
        } catch (const std::invalid_argument&) {
            too_many_rejected = true;
        }
        CHECK(too_many_rejected);
        CHECK(limited.state() == OnlinePredictiveVisemeState::Idle);

        OnlinePredictiveVisemePlanner overflowing(policy);
        bool begin_overflow_rejected = false;
        try {
            overflowing.begin(18, 48000,
                             std::numeric_limits<std::uint64_t>::max() - 10,
                             sequence());
        } catch (const std::invalid_argument&) {
            begin_overflow_rejected = true;
        }
        CHECK(begin_overflow_rejected);
        CHECK(overflowing.state() == OnlinePredictiveVisemeState::Idle);

        OnlinePredictiveVisemePlanner input_overflow({1, 16});
        input_overflow.begin(19, 48000,
                             std::numeric_limits<std::uint64_t>::max() - 1,
                             {{{Viseme::A, 1.0F,
                                AnimationEvidence::PredictedPronunciation}, 1.0F}});
        bool input_overflow_rejected = false;
        try {
            (void)input_overflow.observe_samples(
                19, std::numeric_limits<std::uint64_t>::max() - 1, 2);
        } catch (const std::invalid_argument&) {
            input_overflow_rejected = true;
        }
        CHECK(input_overflow_rejected);
        CHECK(input_overflow.observed_sample_end() ==
              std::numeric_limits<std::uint64_t>::max() - 1);

        for (const float weight : {std::numeric_limits<float>::quiet_NaN(),
                                   std::numeric_limits<float>::infinity(), -1.0F}) {
            auto invalid_weight = sequence();
            invalid_weight.front().duration_weight = weight;
            OnlinePredictiveVisemePlanner bad_weight(policy);
            bool weight_rejected = false;
            try {
                bad_weight.begin(22, 48000, 0, invalid_weight);
            } catch (const std::invalid_argument&) {
                weight_rejected = true;
            }
            CHECK(weight_rejected);
            CHECK(bad_weight.state() == OnlinePredictiveVisemeState::Idle);
        }
        for (const float confidence : {std::numeric_limits<float>::quiet_NaN(), -0.1F, 1.1F}) {
            auto invalid_confidence = sequence();
            invalid_confidence.front().estimate.confidence = confidence;
            OnlinePredictiveVisemePlanner bad_confidence(policy);
            bool confidence_rejected = false;
            try {
                bad_confidence.begin(23, 48000, 0, invalid_confidence);
            } catch (const std::invalid_argument&) {
                confidence_rejected = true;
            }
            CHECK(confidence_rejected);
            CHECK(bad_confidence.state() == OnlinePredictiveVisemeState::Idle);
        }

        auto invalid_sequence = sequence();
        invalid_sequence.front().estimate.evidence = AnimationEvidence::AudioReactive;
        bool invalid_evidence = false;
        try {
            planner.reset();
            planner.begin(16, 48000, 0, invalid_sequence);
        } catch (const std::invalid_argument&) {
            invalid_evidence = true;
        }
        CHECK(invalid_evidence);
        CHECK(planner.state() == OnlinePredictiveVisemeState::Idle);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
