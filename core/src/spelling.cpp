#include "speech_animation/spelling.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace speech_animation {
namespace {

char ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
}

} // namespace

std::vector<PronunciationUnit> pronunciation_from_spelling(
    std::string_view text, std::size_t max_units) {
    if (max_units == 0) {
        throw std::invalid_argument("spelling pronunciation capacity must be positive");
    }
    // shortcut: Prepared spelling is not a phoneme stream. Use a G2P provider
    // when pronunciation accuracy, rather than a visual approximation, is needed.
    std::vector<PronunciationUnit> units;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 0x80) {
            const char letter = ascii_lower(static_cast<char>(first));
            if (letter >= 'a' && letter <= 'z') {
                if (units.size() == max_units) return {};
                std::string symbol(1, letter);
                const char next = i < text.size() ? ascii_lower(text[i]) : '\0';
                if (letter == 'e' && (next == 'e' || next == 'a')) {
                    symbol = "iy";
                    ++i;
                } else if (letter == 'o' && (next == 'o' || next == 'w')) {
                    symbol = next == 'o' ? "uw" : "ow";
                    ++i;
                } else if (letter == 'o' && next == 'u' && i > 1 &&
                           ascii_lower(text[i - 2]) == 'y') {
                    symbol = "uw";
                    ++i;
                }
                const bool vowel = std::string_view("aeiou").find(letter) != std::string_view::npos;
                units.push_back({std::move(symbol), 0.55F, vowel ? 1.25F : 0.65F});
            } else if (!units.empty() && (letter == ' ' || letter == '\t' || letter == '\r' ||
                       letter == '\n' || letter == ',' || letter == '.' || letter == '!' ||
                       letter == '?' || letter == ':' || letter == ';')) {
                const bool strong = letter == '.' || letter == '!' || letter == '?' || letter == ';';
                const bool separator = units.back().symbol == "pau" || units.back().symbol == "sp";
                if (!separator) {
                    if (units.size() == max_units) return {};
                    const bool whitespace = letter == ' ' || letter == '\t' ||
                                            letter == '\r' || letter == '\n';
                    units.push_back({strong ? "pau" : "sp", 0.65F, whitespace ? 0.35F : 0.8F});
                } else if (strong) {
                    units.back() = {"pau", 0.65F, 0.8F};
                }
            }
            continue;
        }

        if ((first != 0xD0 && first != 0xD1) || i >= text.size()) continue;
        const auto second = static_cast<unsigned char>(text[i]);
        if (second < 0x80 || second >= 0xC0) continue;
        ++i;
        unsigned code = ((first & 0x1F) << 6) | (second & 0x3F);
        if (code >= 0x410 && code <= 0x42F) code += 0x20;
        if (code == 0x401) code = 0x451;
        if ((code < 0x430 || code > 0x44F) && code != 0x451) continue;
        if (code == 0x44A || code == 0x44C) continue;
        if (units.size() == max_units) return {};
        std::string symbol{
            static_cast<char>(0xC0 | (code >> 6)),
            static_cast<char>(0x80 | (code & 0x3F)),
        };
        switch (code) {
        case 0x431: symbol = "b"; break;
        case 0x432: symbol = "v"; break;
        case 0x43C: symbol = "m"; break;
        case 0x43F: symbol = "p"; break;
        case 0x444: symbol = "f"; break;
        }
        PronunciationUnit unit{std::move(symbol), 0.65F, 0.7F};
        const auto value = PronunciationVisemeMapper::map(unit).estimate.value;
        if (value != Viseme::Neutral && value != Viseme::Closed && value != Viseme::FV)
            unit.duration_weight = 1.3F;
        units.push_back(std::move(unit));
    }
    return units;
}

} // namespace speech_animation
