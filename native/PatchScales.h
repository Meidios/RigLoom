#pragma once

#include <array>

namespace vstools {

inline constexpr std::array<unsigned,15> patchScaleMasks {
        0xAB5, 0x5AD, 0x6AD, 0x5AB, 0xAD5, 0x6B5, 0x56B,
        0x295, 0x4A9, 0x4E9, 0x555, 0xFFF, 0x9AD, 0xAAD, 0x6DB
};

inline int scaleSemitones(int scale, int degree) {
    const auto notes=patchScaleMasks[(size_t)scale];
    for(int note=0;;++note)
        if((notes & (1u<<(note%12))) && degree--==0) return note;
}

}
