#pragma once

#include "speech_animation/predictive.hpp"

#include <cstddef>
#include <string_view>
#include <vector>

namespace speech_animation {

// Low-confidence EN/RU spelling approximation, not G2P or acoustic evidence.
// Unsupported characters are ignored; overflow returns an empty sequence so
// callers can use audio-reactive fallback instead of a partial pronunciation.
// max_units must be positive, otherwise std::invalid_argument is thrown.
std::vector<PronunciationUnit> pronunciation_from_spelling(
    std::string_view text, std::size_t max_units = 4096);

} // namespace speech_animation
