#pragma once
#include "Chain.h"
#include <icu.h>
#include <memory>
#include <string>
#include <vector>

namespace vstools {
// Compile on graph construction. Rendering only reads the immutable step values.
struct TextPattern {
    juce::String text;
    std::vector<double> values;
    std::vector<bool> rests;
    struct Step { double first, last, firstSpan; };

    Step stepAt(size_t index, juce::int64 ordinal, double chaos, uint32_t seed) const {
        const double base=values[index];
        if(chaos==0 || rests[index])return {base,base,1.};
        // MurmurHash3's finalizer mixes the glyph value and signed step counter.
        // Independent bit fields select the first level, second level and split strength.
        const auto ticks=static_cast<uint64_t>(ordinal);
        uint32_t bits=uint32_t(base*4294967295.) ^ uint32_t(ticks)
            ^ (uint32_t(ticks>>32)*0x9e3779b9u) ^ 0xa511e9b3u;
        // Seed 1 is the original Chaos sequence used by older snapshots.
        bits^=(seed^1u)*0x27d4eb2du;
        bits=(bits^(bits>>16))*0x85ebca6bu;
        bits=(bits^(bits>>13))*0xc2b2ae35u;
        bits^=bits>>16;
        const double first=juce::jmap(chaos,base,double(bits&2047)/2047.);
        const double split=juce::jlimit(0.,1.,(chaos-.5)*4.-3.*(bits>>22)/1023.);
        const double last=juce::jmap(split,first,double((bits>>11)&2047)/2047.);
        return {first,last,1.-.5*split};
    }
    explicit TextPattern(const juce::String& source) : text(source) {
        if (text.isEmpty()) return;
        const auto utf16 = text.toUTF16();
        const auto* data = reinterpret_cast<const UChar*>(utf16.getAddress());
        const auto length = static_cast<int32_t>(std::char_traits<UChar>::length(data));
        UErrorCode error = U_ZERO_ERROR;
        const auto* nfc = unorm2_getNFCInstance(&error);
        std::unique_ptr<UBreakIterator, decltype(&ubrk_close)> breaks(
            ubrk_open(UBRK_CHARACTER, "root", data, length, &error), &ubrk_close);
        require(U_SUCCESS(error), "Cannot segment Text Modulator input.");
        std::vector<UChar> normalized(32);
        for (int start = ubrk_first(breaks.get()), end; (end = ubrk_next(breaks.get())) != UBRK_DONE; start = end) {
            int size = unorm2_normalize(nfc, data + start, end - start, normalized.data(), (int)normalized.size(), &error);
            if (error == U_BUFFER_OVERFLOW_ERROR) {
                normalized.resize(size);
                error = U_ZERO_ERROR;
                size = unorm2_normalize(nfc, data + start, end - start, normalized.data(), size, &error);
            }
            require(U_SUCCESS(error), "Cannot normalize Text Modulator input.");
            const auto ch = normalized[0];
            const bool newline = ch == '\r' || ch == '\n';
            const bool stop = newline || (size == 1 && (ch == '.' || ch == u'。'));
            if (stop || (size == 1 && (ch == ',' || ch == u'，' || u_isUWhiteSpace(ch)))) {
                values.insert(values.end(), stop ? 2 : 1, 0.);
                rests.insert(rests.end(), stop ? 2 : 1, true);
            } else if (size == 1 && ((ch >= '0' && ch <= '9') || (ch >= u'０' && ch <= u'９'))) {
                rests.push_back(false);
                values.push_back((ch - (ch >= u'０' ? u'０' : u'0')) / 9.);
            } else {
                rests.push_back(false);
                uint32_t hash = 2166136261u;
                for (int i = 0; i < size; ++i) hash = (hash ^ normalized[i]) * 16777619u;
                // Avalanche nearby characters before converting to an amplitude.
                hash ^= hash >> 16;
                hash *= 0x85ebca6bu;
                hash ^= hash >> 13;
                values.push_back(hash / 4294967295.);
            }
        }
    }
};
}
