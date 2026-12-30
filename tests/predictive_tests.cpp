#include <speech_animation/speech_animation.hpp>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace speech_animation;

static void check(bool condition, const char* expression, int line) {
    if (!condition) {
        throw std::runtime_error("CHECK failed at line " + std::to_string(line) +
                                 ": " + expression);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

int main() {
    try {
        const auto english = pronunciation_from_spelling("EEeaOOowyou");
        const char* english_symbols[] = {"iy", "iy", "uw", "ow", "y", "uw"};
        CHECK(english.size() == 6);
        for (std::size_t i = 0; i < english.size(); ++i) {
            CHECK(english[i].symbol == english_symbols[i]);
            CHECK(english[i].confidence == 0.55F);
            CHECK(english[i].duration_weight == (i == 4 ? 0.65F : 1.25F));
        }
        const auto english_visemes = PronunciationVisemeMapper::map_sequence(english);
        CHECK(english_visemes[0].estimate.value == Viseme::I);
        CHECK(english_visemes[2].estimate.value == Viseme::U);
        CHECK(english_visemes[3].estimate.value == Viseme::O);
        CHECK(english_visemes[4].estimate.value == Viseme::Neutral);

        const auto separators = pronunciation_from_spelling("... A  ,!? \r\nB\tC");
        CHECK(separators.size() == 5);
        CHECK(separators[0].symbol == "a");
        CHECK(separators[1].symbol == "pau" && separators[1].duration_weight == 0.8F);
        CHECK(separators[2].symbol == "b");
        CHECK(separators[3].symbol == "sp" && separators[3].duration_weight == 0.35F);
        CHECK(separators[4].symbol == "c");
        CHECK(PronunciationVisemeMapper::map(separators[1]).separator == PronunciationBreak::Phrase);
        CHECK(PronunciationVisemeMapper::map(separators[3]).separator == PronunciationBreak::Word);

        // Uppercase Cyrillic bilabials, labiodentals, signs, yo and the glide.
        const auto russian = pronunciation_from_spelling(
            "\xD0\x91\xD0\x92\xD0\x9C\xD0\x9F\xD0\xA4\xD0\xAA\xD0\xAC\xD0\x81\xD0\x99");
        const char* russian_symbols[] = {"b", "v", "m", "p", "f", "\xD1\x91", "\xD0\xB9"};
        const Viseme russian_values[] = {Viseme::Closed, Viseme::FV, Viseme::Closed,
            Viseme::Closed, Viseme::FV, Viseme::O, Viseme::Neutral};
        CHECK(russian.size() == 7);
        for (std::size_t i = 0; i < russian.size(); ++i) {
            CHECK(russian[i].symbol == russian_symbols[i]);
            CHECK(russian[i].confidence == 0.65F);
            const auto mapped_unit = PronunciationVisemeMapper::map(russian[i]);
            CHECK(mapped_unit.estimate.value == russian_values[i]);
            CHECK(mapped_unit.estimate.evidence == AnimationEvidence::PredictedPronunciation);
            CHECK(mapped_unit.estimate.confidence < 1.0F);
            CHECK(russian[i].duration_weight == (i == 5 ? 1.3F : 0.7F));
        }
        CHECK(pronunciation_from_spelling("").empty());
        CHECK(pronunciation_from_spelling("123_\xD0").empty());
        CHECK(pronunciation_from_spelling("abc", 2).empty()); // Never a partial sequence.
        CHECK(pronunciation_from_spelling("a!!!", 2).size() == 2);
        CHECK(pronunciation_from_spelling("a\xD1\x8C", 1).size() == 1); // Ignored sign at capacity.
        bool zero_capacity_rejected = false;
        try {
            (void)pronunciation_from_spelling("a", 0);
        } catch (const std::invalid_argument&) {
            zero_capacity_rejected = true;
        }
        CHECK(zero_capacity_rejected);

        const auto mapped = PronunciationVisemeMapper::map_sequence({
            {"p", 1.0F, 1.0F}, {"a", 0.9F, 2.0F}, {"f", 0.8F, 1.0F},
            {"unsupported", 1.0F, 1.0F},
        });
        CHECK(mapped.size() == 4);
        CHECK(mapped[0].estimate.value == Viseme::Closed);
        CHECK(mapped[1].estimate.value == Viseme::A);
        CHECK(mapped[2].estimate.value == Viseme::FV);
        CHECK(mapped[3].estimate.value == Viseme::Neutral);
        CHECK(mapped[3].estimate.confidence < 1.0F);
        CHECK(mapped[1].estimate.evidence == AnimationEvidence::PredictedPronunciation);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"\xD0\xB0", 1.0F, 1.0F}).estimate.value == Viseme::A);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"\xD0\xBE", 1.0F, 1.0F}).estimate.value == Viseme::O);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"\xD1\x8B", 1.0F, 1.0F}).estimate.value == Viseme::I);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"\xD0\xB9", 1.0F, 1.0F}).estimate.value == Viseme::Neutral);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"A", 1.0F, 1.0F}).estimate.value == Viseme::A);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"\xD0\x90", 1.0F, 1.0F}).estimate.value == Viseme::Neutral);
        const auto empty = PronunciationVisemeMapper::map(PronunciationUnit{"", 1.0F, 1.0F});
        CHECK(empty.estimate.value == Viseme::Neutral);
        CHECK(empty.estimate.confidence < 1.0F);
        CHECK(PronunciationVisemeMapper::map(PronunciationUnit{"sil", 1.0F, 1.0F}).estimate.value == Viseme::Closed);

        struct CyrillicVowelCase {
            const char* symbol;
            Viseme value;
            float confidence_multiplier;
        };
        const CyrillicVowelCase vowel_cases[] = {
            {"\xD0\xB0", Viseme::A, 1.0F},   // а
            {"\xD1\x8D", Viseme::E, 1.0F},   // э
            {"\xD0\xB5", Viseme::E, 0.75F},  // е
            {"\xD1\x91", Viseme::O, 0.75F},  // ё
            {"\xD0\xB8", Viseme::I, 1.0F},   // и
            {"\xD1\x8B", Viseme::I, 0.75F},  // ы
            {"\xD0\xBE", Viseme::O, 1.0F},   // о
            {"\xD1\x83", Viseme::U, 1.0F},   // у
            {"\xD1\x8E", Viseme::U, 0.75F},  // ю
            {"\xD1\x8F", Viseme::A, 0.75F},  // я
        };
        for (const auto& vowel_case : vowel_cases) {
            const auto estimate = PronunciationVisemeMapper::map(
                PronunciationUnit{vowel_case.symbol, 1.0F, 1.0F}).estimate;
            CHECK(estimate.value == vowel_case.value);
            CHECK(std::fabs(estimate.confidence - vowel_case.confidence_multiplier) < 1.0e-6F);
            CHECK(estimate.evidence == AnimationEvidence::PredictedPronunciation);
        }

        PredictiveVisemePlanner mapped_planner(SpeechContext{41, 48000, 800, "mafa"});
        const auto mapped_cues = mapped_planner.plan(mapped);
        CHECK(mapped_cues.size() == mapped.size());
        CHECK(mapped_cues.front().sample_begin == 0);
        CHECK(mapped_cues.back().sample_begin + mapped_cues.back().sample_count == 800);

        SpeechContext context{42, 48000, 1000, "ma-ka"};
        PredictiveVisemePlanner planner(context);
        const auto cues = planner.plan({
            {{Viseme::A, 0.9F, AnimationEvidence::PredictedPronunciation}, 1.0F},
            {{Viseme::Closed, 0.8F, AnimationEvidence::PredictedPronunciation}, 1.0F},
            {{Viseme::A, 0.7F, AnimationEvidence::PredictedPronunciation}, 2.0F},
        });
        CHECK(cues.size() == 3);
        CHECK(cues[0].sample_begin == 0 && cues[0].sample_count == 250);
        CHECK(cues[1].sample_begin == 250 && cues[1].sample_count == 250);
        CHECK(cues[2].sample_begin == 500 && cues[2].sample_count == 500);
        CHECK(cues[2].sample_begin + cues[2].sample_count == context.total_sample_count);

        SpeechContext offset_context{43, 48000, 1000, "ma-ka", 2000};
        PredictiveVisemePlanner offset_planner(offset_context);
        const auto offset_cues = offset_planner.plan({
            {{Viseme::A, 1.0F, AnimationEvidence::PredictedPronunciation}, 1.0F},
        });
        CHECK(offset_cues.front().sample_begin == 2000);
        const SpeechAnimationSpan offset_span{43, 2000, 100, 48000, 0.0F, 0.0F,
                                              std::nullopt, SpeechActivity::Active};
        const auto offset_annotated = offset_planner.annotate(offset_span, offset_cues);
        CHECK(offset_annotated.viseme.has_value());
        CHECK(offset_annotated.viseme->value == Viseme::A);
        CHECK(offset_annotated.sample_begin == offset_span.sample_begin);
        CHECK(offset_annotated.sample_count == offset_span.sample_count);
        CHECK(offset_annotated.sample_rate == offset_span.sample_rate);

        SpeechAnimationSpan span{42, 600, 100, 48000, 0.0F, 0.0F, std::nullopt,
                                 SpeechActivity::Active};
        const auto annotated = planner.annotate(span, cues);
        CHECK(annotated.viseme.has_value());
        CHECK(annotated.viseme->value == Viseme::A);
        CHECK(annotated.viseme->evidence == AnimationEvidence::PredictedPronunciation);

        SpeechAnimationSpan outside = span;
        outside.sample_begin = 1000;
        outside.viseme = VisemeEstimate{
            Viseme::Closed, 1.0F, AnimationEvidence::AudioReactive};
        CHECK(!planner.annotate(outside, cues).viseme.has_value());

        bool rejected_audio_evidence = false;
        try {
            (void)planner.plan({{{Viseme::A, 1.0F, AnimationEvidence::AudioReactive}, 1.0F}});
        } catch (const std::invalid_argument&) {
            rejected_audio_evidence = true;
        }
        CHECK(rejected_audio_evidence);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
