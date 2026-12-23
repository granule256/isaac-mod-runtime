#pragma once

#include <string_view>

namespace isaac::runtime {

struct DisplayOptions {
    bool triple{true};
    bool generation{true};

    bool Decode(std::string_view text) noexcept {
        if (text.size() != 2 || (text[0] != '2' && text[0] != '3') ||
            (text[1] != '0' && text[1] != '1')) return false;
        triple = text[0] == '3';
        generation = text[1] == '1';
        return true;
    }
    std::string_view Encode() const noexcept {
        return triple ? (generation ? "31" : "30") : (generation ? "21" : "20");
    }
};

struct DisplaySettings {
    DisplayOptions active{false, false}, requested{false, false};
    bool available{}, bufferSaveFailed{}, generationSaveFailed{};
};
inline DisplaySettings g_DisplaySettings{};

} // namespace isaac::runtime
