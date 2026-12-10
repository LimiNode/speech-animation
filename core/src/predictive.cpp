#include "speech_animation/predictive.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>

namespace speech_animation {
namespace {

float clamp01(float value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0F;
    }
    return std::max(0.0F, std::min(1.0F, value));
}

std::string ascii_lower(std::string value) {
    for (char& character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte >= static_cast<unsigned char>('A') &&
            byte <= static_cast<unsigned char>('Z')) {
            character = static_cast<char>(byte + ('a' - 'A'));
        }
    }
    return value;
}

bool is_any(const std::string& symbol, std::initializer_list<const char*> values) {
    return std::any_of(values.begin(), values.end(), [&symbol](const char* value) {
        return symbol == value;
    });
}

bool is_vowel(Viseme value) noexcept {
    return value == Viseme::A || value == Viseme::E || value == Viseme::I ||
           value == Viseme::O || value == Viseme::U;
}

void validate_estimate(const VisemeEstimate& estimate) {
    if (!std::isfinite(estimate.confidence) ||
        estimate.confidence < 0.0F || estimate.confidence > 1.0F) {
        throw std::invalid_argument("predicted viseme confidence must be in [0, 1]");
    }
    if (estimate.evidence != AnimationEvidence::PredictedPronunciation) {
        throw std::invalid_argument(
            "predictive viseme cues require PredictedPronunciation evidence");
    }
}

std::uint64_t end_sample(std::uint64_t begin, std::uint32_t count) {
    if (count == 0 || begin > std::numeric_limits<std::uint64_t>::max() - count) {
        throw std::invalid_argument("predicted viseme cue has an invalid sample range");
    }
    return begin + count;
}

} // namespace

PredictedVisemeSpec PronunciationVisemeMapper::map(const PronunciationUnit& unit) {
    const auto symbol = ascii_lower(unit.symbol);
    PredictedVisemeSpec result;
    result.estimate.confidence = clamp01(unit.confidence);
    result.estimate.evidence = AnimationEvidence::PredictedPronunciation;
    result.duration_weight = std::isfinite(unit.duration_weight) && unit.duration_weight > 0.0F
        ? unit.duration_weight
        : 1.0F;

    // Providers may use ASCII phoneme names (for example ARPAbet-like vowel
    // labels) or UTF-8 Cyrillic letters. Cyrillic letters are only an
    // approximate spelling-level input: they are not confirmed phonemes, and
    // context-dependent iotated vowels receive reduced confidence.
    if (symbol.empty()) {
        result.estimate.value = Viseme::Neutral;
        result.estimate.confidence *= 0.25F;
    } else if (is_any(symbol, {"sil", "sp", "pau", "pause", "<sil>"})) {
        result.estimate.value = Viseme::Closed;
        result.estimate.confidence *= 0.75F;
        result.separator = is_any(symbol, {"pau", "pause"}) ?
            PronunciationBreak::Phrase : PronunciationBreak::Word;
    } else if (is_any(symbol, {"p", "b", "m", "pcl", "bcl", "mcl"})) {
        result.estimate.value = Viseme::Closed;
    } else if (is_any(symbol, {"f", "v", "fcl", "vcl"})) {
        result.estimate.value = Viseme::FV;
    } else if (is_any(symbol, {"a", "aa", "ah", "\xD0\xB0"})) {
        result.estimate.value = Viseme::A;
    } else if (is_any(symbol, {"\xD1\x8F"})) {
        result.estimate.value = Viseme::A;
        result.estimate.confidence *= 0.75F;
    } else if (is_any(symbol, {"e", "ee", "eh", "ey", "\xD1\x8D"})) {
        result.estimate.value = Viseme::E;
    } else if (is_any(symbol, {"\xD0\xB5"})) {
        result.estimate.value = Viseme::E;
        result.estimate.confidence *= 0.75F;
    } else if (is_any(symbol, {"i", "ih", "iy", "\xD0\xB8"})) {
        result.estimate.value = Viseme::I;
    } else if (is_any(symbol, {"\xD1\x8B"})) {
        result.estimate.value = Viseme::I;
        result.estimate.confidence *= 0.75F;
    } else if (is_any(symbol, {"\xD0\xB9"})) {
        result.estimate.value = Viseme::Neutral;
        result.estimate.confidence *= 0.35F;
    } else if (is_any(symbol, {"o", "ao", "ow", "\xD0\xBE"})) {
        result.estimate.value = Viseme::O;
    } else if (is_any(symbol, {"\xD1\x91"})) {
        result.estimate.value = Viseme::O;
        result.estimate.confidence *= 0.75F;
    } else if (is_any(symbol, {"u", "uh", "uw", "\xD1\x83"})) {
        result.estimate.value = Viseme::U;
    } else if (is_any(symbol, {"\xD1\x8E"})) {
        result.estimate.value = Viseme::U;
        result.estimate.confidence *= 0.75F;
    } else {
        result.estimate.value = Viseme::Neutral;
        result.estimate.confidence *= 0.35F;
    }
    return result;
}

std::vector<PredictedVisemeSpec> PronunciationVisemeMapper::map_sequence(
    const std::vector<PronunciationUnit>& pronunciation) {
    std::vector<PredictedVisemeSpec> result;
    result.reserve(pronunciation.size());
    for (const auto& unit : pronunciation) {
        result.push_back(map(unit));
    }
    return result;
}

PredictiveVisemePlanner::PredictiveVisemePlanner(SpeechContext context)
    : context_(std::move(context)) {
    if (context_.sample_rate == 0 || context_.total_sample_count == 0 ||
        context_.total_sample_count > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument(
            "speech context requires a sample rate and uint32 sample count");
    }
    if (context_.utterance_id == 0) {
        throw std::invalid_argument("speech context requires a non-zero utterance id");
    }
    if (context_.first_sample > std::numeric_limits<std::uint64_t>::max() -
                                  context_.total_sample_count) {
        throw std::invalid_argument("speech context sample range overflows");
    }
}

std::vector<PredictedVisemeCue> PredictiveVisemePlanner::plan(
    const std::vector<PredictedVisemeSpec>& sequence) const {
    if (sequence.empty() || sequence.size() > context_.total_sample_count) {
        throw std::invalid_argument("invalid predictive viseme sequence length");
    }

    double total_weight = 0.0;
    for (const auto& spec : sequence) {
        validate_estimate(spec.estimate);
        if (!std::isfinite(spec.duration_weight) || spec.duration_weight <= 0.0F) {
            throw std::invalid_argument("predictive viseme duration weight must be positive");
        }
        total_weight += static_cast<double>(spec.duration_weight);
    }

    const auto sample_count = context_.total_sample_count;
    std::vector<std::uint32_t> counts(sequence.size(), 1);
    const auto remaining = sample_count - sequence.size();
    std::uint64_t assigned = 0;
    std::vector<double> fractions(sequence.size(), 0.0);
    for (std::size_t index = 0; index < sequence.size(); ++index) {
        const double exact = static_cast<double>(remaining) *
            static_cast<double>(sequence[index].duration_weight) / total_weight;
        const auto whole = static_cast<std::uint64_t>(std::floor(exact));
        counts[index] += static_cast<std::uint32_t>(whole);
        assigned += whole;
        fractions[index] = exact - static_cast<double>(whole);
    }
    auto leftovers = remaining - assigned;
    std::vector<std::size_t> order(sequence.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = index;
    }
    std::stable_sort(order.begin(), order.end(), [&fractions](std::size_t left, std::size_t right) {
        return fractions[left] > fractions[right];
    });
    for (std::size_t index = 0; leftovers != 0; ++index, --leftovers) {
        ++counts[order[index % order.size()]];
    }

    std::vector<PredictedVisemeCue> result;
    result.reserve(sequence.size());
    std::uint64_t sample_begin = context_.first_sample;
    for (std::size_t index = 0; index < sequence.size(); ++index) {
        result.push_back({sample_begin, counts[index], sequence[index].estimate});
        sample_begin += counts[index];
    }
    return result;
}

SpeechAnimationSpan PredictiveVisemePlanner::annotate(
    const SpeechAnimationSpan& span,
    const std::vector<PredictedVisemeCue>& cues) const {
    if (span.utterance_id != context_.utterance_id ||
        span.sample_rate != context_.sample_rate || span.sample_count == 0) {
        throw std::invalid_argument("speech span does not match predictive context");
    }
    const auto span_end = end_sample(span.sample_begin, span.sample_count);
    SpeechAnimationSpan result = span;
    result.viseme.reset();
    std::uint64_t best_overlap = 0;
    const auto context_end = context_.first_sample + context_.total_sample_count;
    for (const auto& cue : cues) {
        const auto cue_end = end_sample(cue.sample_begin, cue.sample_count);
        validate_estimate(cue.estimate);
        if (cue.sample_begin < context_.first_sample || cue_end > context_end) {
            throw std::invalid_argument("predicted viseme cue exceeds speech context");
        }
        const auto overlap_begin = std::max(span.sample_begin, cue.sample_begin);
        const auto overlap_end = std::min(span_end, cue_end);
        if (overlap_end > overlap_begin && overlap_end - overlap_begin > best_overlap) {
            best_overlap = overlap_end - overlap_begin;
            result.viseme = cue.estimate;
        }
    }
    return result;
}

OnlinePredictiveVisemePlanner::OnlinePredictiveVisemePlanner(
    OnlinePredictiveVisemePolicy policy)
    : policy_(policy) {
    if (policy_.max_prediction_units == 0) {
        throw std::invalid_argument("online planner prediction capacity must be positive");
    }
}

void OnlinePredictiveVisemePlanner::begin(
    std::uint64_t utterance_id,
    std::uint32_t sample_rate,
    std::uint64_t first_sample,
    const std::vector<PredictedVisemeSpec>& sequence) {
    if (state_ != OnlinePredictiveVisemeState::Idle) {
        throw std::logic_error("online planner requires reset before begin");
    }
    if (utterance_id == 0 || sample_rate == 0 || policy_.samples_per_weight == 0) {
        throw std::invalid_argument(
            "online planner requires utterance, sample rate, and samples_per_weight");
    }
    if (sequence.empty() || sequence.size() > policy_.max_prediction_units) {
        throw std::invalid_argument("invalid online pronunciation sequence length");
    }

    std::vector<Segment> planned;
    planned.reserve(sequence.size());
    std::uint64_t position = first_sample;
    for (const auto& spec : sequence) {
        validate_estimate(spec.estimate);
        if (!std::isfinite(spec.duration_weight) || spec.duration_weight <= 0.0F) {
            throw std::invalid_argument("online planner duration weight must be positive");
        }
        const long double nominal = static_cast<long double>(spec.duration_weight) *
                                    static_cast<long double>(policy_.samples_per_weight);
        if (!std::isfinite(nominal) ||
            nominal > static_cast<long double>(std::numeric_limits<std::uint32_t>::max())) {
            throw std::invalid_argument("online planner duration hint is too large");
        }
        const auto rounded = static_cast<std::uint64_t>(std::floor(nominal + 0.5L));
        const auto count = static_cast<std::uint32_t>(std::max<std::uint64_t>(1, rounded));
        if (position > std::numeric_limits<std::uint64_t>::max() - count) {
            throw std::invalid_argument("online planner sample range overflows");
        }
        planned.push_back({position, count, spec.estimate, spec.separator});
        position += count;
    }

    // Commit only after every input has passed validation. A rejected begin
    // therefore leaves the planner Idle and reusable.
    segments_ = std::move(planned);
    // A homogeneous spelling such as "иии" may be synthesized as one long
    // vowel or several separated ones. Do not spend its letters as durations.
    repeated_vowel_.reset();
    auto first = std::find_if(segments_.begin(), segments_.end(), [](const Segment& segment) {
        return segment.separator == PronunciationBreak::None;
    });
    auto last = std::find_if(segments_.rbegin(), segments_.rend(), [](const Segment& segment) {
        return segment.separator == PronunciationBreak::None;
    }).base();
    if (first != segments_.end() && last - first >= 2 && is_vowel(first->estimate.value) &&
        std::all_of(first, last, [&](const Segment& segment) {
            return segment.separator == PronunciationBreak::None &&
                   segment.estimate.value == first->estimate.value;
        })) {
        repeated_vowel_ = first->estimate;
        for (auto unit = first; unit != last; ++unit)
            repeated_vowel_->confidence = std::min(repeated_vowel_->confidence, unit->estimate.confidence);
    }
    utterance_id_ = utterance_id;
    sample_rate_ = sample_rate;
    first_sample_ = first_sample;
    observed_end_ = first_sample;
    published_end_ = first_sample;
    next_segment_ = 0;
    state_ = OnlinePredictiveVisemeState::Active;
}

std::vector<PredictedVisemeCue> OnlinePredictiveVisemePlanner::observe_samples(
    std::uint64_t utterance_id,
    std::uint64_t first_sample,
    std::uint32_t sample_count) {
    validate_observation(utterance_id, first_sample, sample_count);
    if (acoustic_mode_) {
        throw std::logic_error("cannot mix acoustic hops and nominal sample ranges");
    }
    observed_end_ = first_sample + sample_count;
    return publish_available(observed_end_, false);
}

void OnlinePredictiveVisemePlanner::validate_observation(
    std::uint64_t utterance_id, std::uint64_t first_sample, std::uint32_t sample_count) const {
    validate_event_utterance(utterance_id);
    if (state_ != OnlinePredictiveVisemeState::Active) {
        throw std::logic_error("online planner is not active");
    }
    if (sample_count == 0 || first_sample != observed_end_ ||
        first_sample > std::numeric_limits<std::uint64_t>::max() - sample_count) {
        throw std::invalid_argument("online PCM range is not contiguous or overflows");
    }
}

std::optional<PredictedVisemeCue> OnlinePredictiveVisemePlanner::observe_acoustic_hop(
    std::uint64_t id, std::uint64_t first, std::uint32_t count, SpeechActivity activity, float rms) {
    validate_observation(id, first, count);
    if (!acoustic_mode_ && observed_end_ != first_sample_) {
        throw std::logic_error("cannot mix nominal sample ranges and acoustic hops");
    }
    if (!std::isfinite(rms) || rms < 0 || rms > 1 ||
        (activity != SpeechActivity::Active && activity != SpeechActivity::Silence)) {
        throw std::invalid_argument("invalid acoustic hop evidence");
    }
    acoustic_mode_ = true;
    observed_end_ = first + count;
    if (next_segment_ == segments_.size()) return std::nullopt;
    auto& t = timing_;
    const auto hundred_ms = std::max<std::uint32_t>(1, sample_rate_ / 10);
    // A phrase can have a deep valley even while the absolute activity gate
    // remains open. Use local contrast only for text timing, never for PCM.
    const auto peak_decay = static_cast<float>(std::exp2(-double(count) / (0.4 * sample_rate_)));
    t.recent_peak = std::max(std::min(2 * t.previous_rms, rms), t.recent_peak * peak_decay);
    t.previous_rms = rms; // A single plosive must not suppress subsequent quiet speech.
    const bool weak = rms < t.recent_peak * (t.weak_samples ? 0.16F : 0.10F);
    t.weak_samples = weak ? t.weak_samples + count : 0;
    if (t.weak_samples >= 4ULL * hundred_ms && activity == SpeechActivity::Active) {
        // Reacquire a sustained quieter speaker rather than gating indefinitely.
        t.recent_peak = rms;
        t.weak_samples = 0;
    }
    if (repeated_vowel_) return observe_repeated_vowel(first, count, activity, rms, peak_decay);
    if (activity == SpeechActivity::Silence ||
        t.weak_samples >= std::max<std::uint32_t>(1, hundred_ms * 3 / 10)) {
        if (t.silence < hundred_ms && t.silence + count >= hundred_ms) {
            // Use an actual phrase break only when the text cursor is already
            // at its separator, or has spoken the unit immediately before it.
            const auto i = next_segment_;
            if (segments_[i].separator != PronunciationBreak::None) {
                ++next_segment_;
                t.elapsed = 0;
            } else if (t.elapsed && i + 1 < segments_.size() &&
                       segments_[i + 1].separator != PronunciationBreak::None) {
                next_segment_ += 2;
                t.elapsed = 0;
            } else if (t.elapsed && i + 2 < segments_.size() &&
                       segments_[i + 1].estimate.value == Viseme::Neutral &&
                       segments_[i + 2].separator == PronunciationBreak::Phrase) {
                // An unshaped trailing consonant is not a new syllable. Never
                // skip a vowel or an actual Closed/FV articulation at a break.
                next_segment_ += 3;
                t.elapsed = 0;
            }
            t.matched = false;
            t.last_vowel.reset(); // An inter-phrase pause is not speaking tempo.
        }
        t.silence += count;
        t.in_nucleus = false;
        t.rising = 0;
        t.valley = t.peak = 0;
        t.candidate_at.reset();
        return std::nullopt;
    }

    t.silence = 0;
    t.active_samples += count;
    // Spaces and terminal punctuation are not bilabial closures. At an internal
    // phrase break, leave room for an observed valley or resume on a bounded timeout.
    const auto next_spoken = [&](std::size_t index) {
        while (index < segments_.size() && segments_[index].separator != PronunciationBreak::None)
            ++index;
        return index;
    };
    const bool awaiting_break = segments_[next_segment_].separator == PronunciationBreak::Phrase;
    const auto spoken = next_spoken(next_segment_);
    if (awaiting_break && next_segment_ != 0 && spoken < segments_.size() &&
        t.elapsed < 2ULL * hundred_ms) {
        t.elapsed += count;
        return std::nullopt; // Wait only for animation evidence, never for playback.
    }
    if (next_segment_ != spoken) t.elapsed = 0;
    next_segment_ = spoken;
    if (next_segment_ == segments_.size()) return std::nullopt;

    const auto& current = segments_[next_segment_];
    const auto following = next_spoken(next_segment_ + 1);
    const bool vowel = is_vowel(current.estimate.value);
    const bool final_vowel = vowel && following == segments_.size();

    // A sustained rise from a trough suggests a syllable nucleus; a single
    // impulse does not. Relative levels also work on quiet, active speech.
    if (t.in_nucleus) {
        // A terminal nucleus may get gradually quieter without ending. Use a
        // 200 ms peak half-life there, retaining the normal release for other units.
        t.peak = std::max(final_vowel ? t.peak * peak_decay * peak_decay : t.peak, rms);
        if (rms <= t.peak * 0.55F) {
            t.in_nucleus = false;
            t.candidate_at.reset();
            t.valley = rms;
            t.rising = 0;
            t.peak = 0;
        }
    } else {
        t.valley = std::min(t.valley, rms);
        if (rms > t.valley * 1.5F && rms >= t.peak * 0.60F) {
            t.peak = std::max(t.peak, rms);
            t.rising += count;
            if (t.rising >= std::max<std::uint32_t>(1, sample_rate_ / 50)) {
                t.in_nucleus = true;
                t.candidate_at = observed_end_;
            }
        } else {
            t.rising = 0;
            t.peak = 0;
        }
    }

    const bool candidate = t.candidate_at && observed_end_ - *t.candidate_at <= hundred_ms;
    const auto nominal = std::max<std::uint64_t>(1, std::llround(current.sample_count * t.tempo));
    const bool before_vowel = following < segments_.size() &&
                              is_vowel(segments_[following].estimate.value);
    // Repeated vowel units can represent one sustained sound (e.g. "aaaa").
    // An unclaimed new nucleus or a different intervening unit must not extend it.
    if (final_vowel && !t.matched && t.elapsed >= nominal && t.in_nucleus &&
        !t.candidate_at && t.last_vowel) {
        t.matched = std::all_of(segments_.begin() + *t.last_vowel,
                                segments_.begin() + next_segment_, [&](const Segment& segment) {
            return segment.separator == PronunciationBreak::None &&
                   segment.estimate.value == current.estimate.value;
        });
    }

    // Bound corrections before the end: weak/missed nuclei must never stall
    // the text, and a transient cannot skip words.
    bool advance = t.elapsed >= nominal;
    if (vowel && t.matched) {
        advance = (!final_vowel && t.elapsed >= nominal * 2) ||
                  (t.elapsed >= (nominal + 1) / 2 && (!t.in_nucleus || candidate));
    } else if (!vowel && before_vowel) {
        advance = t.elapsed >= nominal + (nominal + 1) / 2 ||
                  (candidate && t.elapsed >= (nominal + 1) / 2);
    }
    if (advance) {
        ++next_segment_;
        t.elapsed = 0;
        t.matched = false;
        if (following < segments_.size()) {
            for (; next_segment_ < following; ++next_segment_) {
                if (segments_[next_segment_].separator == PronunciationBreak::Phrase) {
                    t.candidate_at.reset();
                    t.last_vowel.reset();
                    return std::nullopt;
                }
            }
        }
        next_segment_ = following;
        if (following == segments_.size()) return std::nullopt;
    }
    const auto& estimate = segments_[next_segment_].estimate;
    if (candidate && is_vowel(estimate.value) && !t.matched) {
        const auto nucleus = t.active_samples - (observed_end_ - *t.candidate_at);
        if (t.last_vowel && *t.last_vowel < next_segment_) {
            const auto& previous = segments_[*t.last_vowel];
            const auto& now = segments_[next_segment_];
            const auto predicted_gap = now.sample_begin + now.sample_count / 2 -
                                       (previous.sample_begin + previous.sample_count / 2);
            // Only consecutive expected vowels can form a cadence pair. Never
            // infer that a missing syllable was spoken during an unrelated peak.
            const bool missed = std::any_of(segments_.begin() + *t.last_vowel + 1,
                                            segments_.begin() + next_segment_,
                                [](const Segment& s) { return is_vowel(s.estimate.value); });
            const double ratio = double(nucleus - t.last_nucleus) / predicted_gap;
            if (!missed && ratio >= 0.5 && ratio <= 2.5) {
                t.tempo = std::clamp(0.5 * t.tempo + 0.5 * ratio, 0.65, 2.0);
            }
        }
        t.last_vowel = next_segment_;
        t.last_nucleus = nucleus;
        t.matched = true;
        t.candidate_at.reset(); // This nucleus cannot also claim the following vowel.
    }
    t.elapsed += count;
    published_end_ = observed_end_;
    return PredictedVisemeCue{first, count, estimate};
}

std::optional<PredictedVisemeCue> OnlinePredictiveVisemePlanner::observe_repeated_vowel(
    std::uint64_t first, std::uint32_t count, SpeechActivity activity, float rms, float peak_decay) {
    auto& t = timing_;
    if (activity == SpeechActivity::Silence ||
        t.weak_samples >= std::max<std::uint64_t>(1, std::uint64_t{sample_rate_} * 3 / 100)) {
        t.in_nucleus = false;
        t.rising = 0;
        t.peak = 0;
        t.valley = rms;
        return std::nullopt;
    }
    if (t.in_nucleus) {
        t.peak = std::max(rms, t.peak * peak_decay * peak_decay);
        if (rms <= t.peak * 0.55F) {
            t.in_nucleus = false;
            t.rising = 0;
            t.valley = rms;
            t.peak = 0;
            return std::nullopt;
        }
    } else {
        if (rms > t.valley * 1.5F && rms >= t.recent_peak * 0.16F) {
            t.rising += count;
            t.peak = std::max(t.peak, rms);
        } else {
            t.rising = 0;
            t.peak = 0;
            t.valley = std::min(t.valley, rms);
        }
        // A single transient, even after a pause, cannot re-open the vowel.
        if (t.rising < std::max<std::uint32_t>(1, sample_rate_ / 50)) return std::nullopt;
        t.in_nucleus = true;
    }
    published_end_ = observed_end_;
    return PredictedVisemeCue{first, count, *repeated_vowel_};
}

std::vector<PredictedVisemeCue> OnlinePredictiveVisemePlanner::complete(
    std::uint64_t utterance_id) {
    validate_event_utterance(utterance_id);
    if (state_ == OnlinePredictiveVisemeState::Idle) {
        throw std::logic_error("online planner has no active utterance");
    }
    if (state_ != OnlinePredictiveVisemeState::Active) {
        return {};
    }
    auto result = acoustic_mode_ ? std::vector<PredictedVisemeCue>{} :
                                  publish_available(observed_end_, true);
    state_ = OnlinePredictiveVisemeState::Completed;
    return result;
}

void OnlinePredictiveVisemePlanner::cancel(std::uint64_t utterance_id) {
    validate_event_utterance(utterance_id);
    if (state_ == OnlinePredictiveVisemeState::Idle) {
        throw std::logic_error("online planner has no active utterance");
    }
    if (state_ == OnlinePredictiveVisemeState::Active) {
        state_ = OnlinePredictiveVisemeState::Cancelled;
        segments_.clear();
        next_segment_ = 0;
    }
}

void OnlinePredictiveVisemePlanner::reset() noexcept {
    state_ = OnlinePredictiveVisemeState::Idle;
    utterance_id_ = 0;
    sample_rate_ = 0;
    first_sample_ = 0;
    observed_end_ = 0;
    published_end_ = 0;
    segments_.clear();
    next_segment_ = 0;
    acoustic_mode_ = false;
    timing_ = {};
    repeated_vowel_.reset();
}

std::vector<PredictedVisemeCue> OnlinePredictiveVisemePlanner::publish_available(
    std::uint64_t observed_end,
    bool allow_partial) {
    std::vector<PredictedVisemeCue> result;
    while (next_segment_ < segments_.size()) {
        const auto& segment = segments_[next_segment_];
        const auto segment_end = segment.sample_begin + segment.sample_count;
        if (observed_end <= segment.sample_begin) {
            break;
        }
        if (observed_end < segment_end) {
            if (allow_partial) {
                const auto count = static_cast<std::uint32_t>(observed_end - segment.sample_begin);
                if (count != 0) {
                    result.push_back({segment.sample_begin, count, segment.estimate});
                    published_end_ = observed_end;
                    ++next_segment_;
                }
            }
            break;
        }
        result.push_back({segment.sample_begin, segment.sample_count, segment.estimate});
        published_end_ = segment_end;
        ++next_segment_;
    }
    return result;
}

void OnlinePredictiveVisemePlanner::validate_event_utterance(
    std::uint64_t utterance_id) const {
    if (utterance_id == 0) {
        throw std::invalid_argument("online event utterance id must be non-zero");
    }
    if (state_ == OnlinePredictiveVisemeState::Idle) {
        throw std::logic_error("online planner has no active utterance");
    }
    if (utterance_id != utterance_id_) {
        throw std::invalid_argument("online event belongs to a different utterance");
    }
}

} // namespace speech_animation
