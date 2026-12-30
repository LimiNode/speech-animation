#include <speech_animation/speech_animation.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace speech_animation;

static void check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        throw std::runtime_error(std::string(file) + ":" + std::to_string(line) +
                                 ": CHECK failed: " + expression);
    }
}

#define CHECK(expression) check((expression), #expression, __FILE__, __LINE__)

static std::vector<SpeechAnimationSpan> collect(SpeechAnimationAnalyzer& analyzer,
                                                const PcmChunk& chunk) {
    auto spans = analyzer.feed(chunk);
    auto tail = analyzer.flush();
    spans.insert(spans.end(), tail.begin(), tail.end());
    return spans;
}

static std::vector<SpeechAnimationSpan> run_partition(const std::vector<float>& pcm,
                                                       const std::vector<std::size_t>& cuts,
                                                       AnalyzerConfig config = {}) {
    SpeechAnimationAnalyzer analyzer(config);
    std::vector<SpeechAnimationSpan> result;
    std::size_t begin = 0;
    for (const std::size_t count : cuts) {
        PcmChunk chunk{7, begin, 48000, pcm.data() + begin,
                       static_cast<std::uint32_t>(count)};
        auto spans = analyzer.feed(chunk);
        result.insert(result.end(), spans.begin(), spans.end());
        begin += count;
    }
    auto tail = analyzer.flush();
    result.insert(result.end(), tail.begin(), tail.end());
    CHECK(begin == pcm.size());
    return result;
}

static void test_activity_floor() {
    constexpr std::size_t hop = 480; // 10 ms at 48 kHz
    constexpr std::size_t prefix = 30 * hop;
    std::vector<float> background(prefix);
    std::uint32_t noise = 42;
    for (float& x : background) {
        noise = 1664525U * noise + 1013904223U;
        x = (static_cast<int>(noise >> 16) - 32768) * (0.0008F / 32768.0F);
    }
    auto phrase = std::vector<float>(10 * hop);
    for (std::size_t i = 0; i < phrase.size(); ++i) {
        phrase[i] = 0.0045F * std::sin(2.0F * 3.14159265F * 220.0F * i / 48000.0F);
    }
    const auto clean = run_partition(phrase, {phrase.size()});
    CHECK(clean.front().activity == SpeechActivity::Active && clean.front().mouth_open > 0.0F);
    std::vector<float> mixed = background;
    mixed.insert(mixed.end(), phrase.begin(), phrase.end());
    mixed.insert(mixed.end(), 4 * hop, 0.5F);
    mixed.insert(mixed.end(), background.begin(), background.end());
    mixed.insert(mixed.end(), phrase.begin(), phrase.end());

    const auto spans = run_partition(mixed, {mixed.size()});
    const auto split = run_partition(mixed, std::vector<std::size_t>(mixed.size(), 1));
    CHECK(spans.size() == split.size());
    for (std::size_t i = 0; i < spans.size(); ++i) {
        CHECK(spans[i].sample_begin == split[i].sample_begin);
        CHECK(spans[i].mouth_open == split[i].mouth_open);
        CHECK(spans[i].activity == split[i].activity);
        CHECK(spans[i].energy == split[i].energy);
        CHECK(spans[i].raw_rms == split[i].raw_rms);
        // After loud speech allow the short raw envelope to decay, not the
        // long animation release. A quiet re-entry must still be audible to the gate.
        if (i < 30 || (i >= 49 && i < 74)) {
            CHECK(spans[i].activity == SpeechActivity::Silence);
            CHECK(spans[i].mouth_open == 0.0F);
            CHECK(spans[i].energy == 0.0F);
        }
    }
    CHECK(spans[30].sample_begin == clean.front().sample_begin + prefix);
    CHECK(spans[30].activity == SpeechActivity::Active && spans[30].mouth_open > 0.0F);
    CHECK(spans[74].activity == SpeechActivity::Active && spans[74].mouth_open > 0.0F);

    // In the hysteresis band an open gate stays open, a closed one stays closed.
    std::vector<float> staircase;
    for (float level : {0.0015F, 0.003F, 0.0015F, 0.0005F, 0.0015F})
        staircase.insert(staircase.end(), 5 * hop, level);
    const auto steps = run_partition(staircase, {staircase.size()});
    CHECK(steps[4].activity == SpeechActivity::Silence);
    CHECK(steps[9].activity == SpeechActivity::Active);
    CHECK(steps[14].activity == SpeechActivity::Active);
    CHECK(steps[19].activity == SpeechActivity::Silence);
    CHECK(steps[24].activity == SpeechActivity::Silence);
    CHECK(std::fabs(steps[24].raw_rms - 0.0015F) < 1e-8F);

    // First use closes with the gate open and a partial hop; neither state
    // may carry into a new utterance at a level inside the hysteresis band.
    SpeechAnimationAnalyzer reuse;
    (void)reuse.feed(PcmChunk{1, 0, 48000, staircase.data() + 5 * hop, 481});
    reuse.reset();
    const auto quiet = collect(reuse, PcmChunk{2, 0, 48000, staircase.data(), 481});
    CHECK(quiet.size() == 2 && quiet[1].sample_count == 1);
    for (const auto& cue : quiet) {
        CHECK(cue.activity == SpeechActivity::Silence && cue.mouth_open == 0.0F);
        CHECK(std::fabs(cue.raw_rms - 0.0015F) < 1e-8F);
    }

    AnalyzerConfig off;
    off.activity_floor_rms = 0.0F;
    CHECK(run_partition(background, {background.size()}, off).front().activity ==
          SpeechActivity::Active);
    for (float level : {-0.1F, 1.1F, std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN()}) {
        AnalyzerConfig cfg;
        cfg.activity_floor_rms = level;
        bool rejected = false;
        try { SpeechAnimationAnalyzer bad(cfg); }
        catch (const std::invalid_argument&) { rejected = true; }
        CHECK(rejected);
    }
}

int main() {
    try {
        test_activity_floor();
        std::vector<float> pcm(5000);
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            pcm[i] = (i % 97 < 48) ? 0.7F : 0.0F;
        }

        AnalyzerConfig hop_config;
        hop_config.output_hop_samples = 480;
        const auto one = run_partition(pcm, {pcm.size()}, hop_config);
        const auto irregular = run_partition(pcm, {13, 1, 777, 409, 3800}, hop_config);
        const auto one_sample = run_partition(pcm, std::vector<std::size_t>(pcm.size(), 1), hop_config);
        AnalyzerConfig duration_hop;
        duration_hop.output_hop_ms = 10.0F;
        const auto derived_hop = run_partition(pcm, {pcm.size()}, duration_hop);
        CHECK(one.size() == 11);
        CHECK(irregular.size() == one.size());
        CHECK(one_sample.size() == one.size());
        CHECK(derived_hop.size() == one.size());
        std::uint32_t total_samples = 0;
        for (std::size_t i = 0; i < one.size(); ++i) {
            CHECK(one[i].sample_begin == irregular[i].sample_begin);
            CHECK(one[i].energy == irregular[i].energy);
            CHECK(one[i].mouth_open == irregular[i].mouth_open);
            CHECK(one[i].activity == irregular[i].activity);
            CHECK(one[i].energy == one_sample[i].energy);
            CHECK(one[i].mouth_open == one_sample[i].mouth_open);
            CHECK(one[i].sample_begin == derived_hop[i].sample_begin);
            CHECK(one[i].sample_count == derived_hop[i].sample_count);
            CHECK(one[i].sample_count == (i + 1 == one.size() ? 200U : 480U));
            total_samples += one[i].sample_count;
        }
        CHECK(total_samples == pcm.size());

        // A complete hop is emitted from feed(); only the final partial hop is pending.
        SpeechAnimationAnalyzer no_flush(hop_config);
        const auto emitted = no_flush.feed(PcmChunk{7, 0, 48000, pcm.data(), 5000});
        CHECK(emitted.size() == 10);
        CHECK(no_flush.flush().size() == 1);
        CHECK(no_flush.flush().empty());

        AnalyzerConfig exact_hop_zero_duration;
        exact_hop_zero_duration.output_hop_samples = 4;
        exact_hop_zero_duration.output_hop_ms = 0.0F;
        SpeechAnimationAnalyzer lifecycle(exact_hop_zero_duration);
        (void)lifecycle.feed(PcmChunk{8, 0, 48000, pcm.data(), 2});
        CHECK(lifecycle.flush().size() == 1);
        CHECK(lifecycle.flushed());
        CHECK(lifecycle.flush().empty());
        bool feed_after_flush_rejected = false;
        try {
            (void)lifecycle.feed(PcmChunk{8, 2, 48000, pcm.data(), 1});
        } catch (const std::logic_error&) {
            feed_after_flush_rejected = true;
        }
        CHECK(feed_after_flush_rejected);
        lifecycle.reset();
        CHECK(!lifecycle.flushed());
        CHECK(lifecycle.feed(PcmChunk{9, 0, 48000, pcm.data(), 1}).empty());

        AnalyzerConfig unit_hop;
        unit_hop.output_hop_samples = 1;
        SpeechAnimationAnalyzer analyzer(unit_hop);
        PcmChunk first{9, 100, 48000, pcm.data(), 10};
        (void)analyzer.feed(first);
        bool rejected = false;
        try {
            PcmChunk out_of_order{9, 50, 48000, pcm.data(), 1};
            (void)analyzer.feed(out_of_order);
        } catch (const std::out_of_range&) {
            rejected = true;
        }
        CHECK(rejected);
        PcmChunk in_order{9, 110, 48000, pcm.data(), 1};
        CHECK(analyzer.feed(in_order).front().sample_begin == 110);
        CHECK(analyzer.flush().empty());

        SpeechAnimationAnalyzer discontinuity(unit_hop);
        (void)discontinuity.feed(PcmChunk{9, 100, 48000, pcm.data(), 1});
        bool gap_rejected = false;
        try {
            (void)discontinuity.feed(PcmChunk{9, 102, 48000, pcm.data(), 1});
        } catch (const std::out_of_range&) {
            gap_rejected = true;
        }
        CHECK(gap_rejected);

        bool utterance_change_rejected = false;
        try {
            (void)discontinuity.feed(PcmChunk{10, 101, 48000, pcm.data(), 1});
        } catch (const std::invalid_argument&) {
            utterance_change_rejected = true;
        }
        CHECK(utterance_change_rejected);

        bool sample_rate_change_rejected = false;
        try {
            (void)discontinuity.feed(PcmChunk{9, 101, 44100, pcm.data(), 1});
        } catch (const std::invalid_argument&) {
            sample_rate_change_rejected = true;
        }
        CHECK(sample_rate_change_rejected);

        // Reset must be equivalent to constructing a fresh analyzer.
        SpeechAnimationAnalyzer reset_analyzer(hop_config);
        PcmChunk utterance_a{10, 0, 48000, pcm.data(), 200};
        (void)reset_analyzer.feed(utterance_a);
        reset_analyzer.reset();
        PcmChunk utterance_b{11, 0, 48000, pcm.data() + 200, 300};
        const auto after_reset = collect(reset_analyzer, utterance_b);

        SpeechAnimationAnalyzer fresh_analyzer(hop_config);
        const auto fresh = collect(fresh_analyzer, utterance_b);
        CHECK(after_reset.size() == fresh.size());
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            CHECK(after_reset[i].utterance_id == fresh[i].utterance_id);
            CHECK(after_reset[i].sample_begin == fresh[i].sample_begin);
            CHECK(after_reset[i].sample_count == fresh[i].sample_count);
            CHECK(after_reset[i].sample_rate == fresh[i].sample_rate);
            CHECK(after_reset[i].energy == fresh[i].energy);
            CHECK(after_reset[i].mouth_open == fresh[i].mouth_open);
            CHECK(after_reset[i].raw_rms == fresh[i].raw_rms);
            CHECK(after_reset[i].activity == fresh[i].activity);
            CHECK(after_reset[i].viseme.has_value() == fresh[i].viseme.has_value());
        }

        AnalyzerConfig invalid;
        invalid.energy_attack_ms = std::numeric_limits<float>::quiet_NaN();
        bool invalid_rejected = false;
        try {
            SpeechAnimationAnalyzer bad(invalid);
        } catch (const std::invalid_argument&) {
            invalid_rejected = true;
        }
        CHECK(invalid_rejected);

        float malformed_samples[] = {
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),
            2.0F,
        };
        SpeechAnimationAnalyzer sanitizing_analyzer(unit_hop);
        const auto sanitized = collect(sanitizing_analyzer,
            PcmChunk{12, 0, 48000, malformed_samples, 3});
        CHECK(sanitized.size() == 3);
        for (const auto& span : sanitized) {
            CHECK(std::isfinite(span.energy));
            CHECK(std::isfinite(span.mouth_open));
        }
        AnalyzerConfig grouped;
        grouped.output_hop_samples = 2;
        SpeechAnimationAnalyzer rms(grouped);
        float samples[] = {-2.0F, malformed_samples[1], -0.25F};
        const auto measured = collect(rms, PcmChunk{13, 0, 48000, samples, 3});
        CHECK(measured.size() == 2);
        CHECK(std::fabs(measured[0].raw_rms - std::sqrt(0.5F)) < 1e-6F);
        CHECK(measured[1].sample_count == 1 && measured[1].raw_rms == 0.25F);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
