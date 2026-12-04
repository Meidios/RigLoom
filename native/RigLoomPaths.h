#pragma once
#include <juce_core/juce_core.h>

namespace vstools {
inline juce::File rigLoomDataFolder() {
    using namespace juce;
    const auto local = SystemStats::getEnvironmentVariable("LOCALAPPDATA", {});
    return (File::isAbsolutePath(local) ? File(local) : File::getSpecialLocation(File::windowsLocalAppData)).getChildFile("RigLoom");
}
}
