#pragma once
#include "RigLoomPaths.h"

namespace vstools {
// Shared by the open views in a DAW process. Other host processes may save the same preference.
class RigLoomAppearance {
public:
    bool gpuEnabled() const {return gpuFile.loadFileAsString().trim()!="off";}
    juce::Result saveGpu(bool enabled) const {
        if(gpuFile.getParentDirectory().createDirectory().failed() || !gpuFile.replaceWithText(enabled?"on":"off"))
            return juce::Result::fail("Could not save the GPU acceleration setting.");
        return juce::Result::ok();
    }
    juce::String current() {
        const auto now=juce::Time::getMillisecondCounterHiRes();
        if (now>=nextRead) {
            const auto text=file.loadFileAsString().trim();
            // Keep the original IDs for saved themes. Retired preferences use the default.
            mode=isValid(text) ? text : "dark";
            nextRead=now+1000.;
        }
        return mode;
    }

    juce::Result save(const juce::String& choice) {
        if (!isValid(choice))
            return juce::Result::fail("Invalid theme option.");
        if (file.getParentDirectory().createDirectory().failed() || !file.replaceWithText(choice))
            return juce::Result::fail("Could not save the theme setting.");
        mode=choice;
        nextRead=juce::Time::getMillisecondCounterHiRes()+1000.;
        return juce::Result::ok();
    }

private:
    static bool isValid(const juce::String& choice) {
        return choice=="dark" || choice=="graphite";
    }
    const juce::File gpuFile=rigLoomDataFolder().getChildFile("gpu.txt");
    const juce::File file=rigLoomDataFolder().getChildFile("appearance.txt");
    juce::String mode="dark";
    double nextRead=0.;
};
}
