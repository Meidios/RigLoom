#pragma once
#include "RigLoomPaths.h"

namespace vstools {
// Shared by the open views in a DAW process. Other host processes may save the same preference.
class RigLoomAppearance {
public:
    bool gpuEnabled() const {return gpuFile.loadFileAsString().trim()!="off";}
    juce::Result saveGpu(bool enabled) const {
        if(gpuFile.getParentDirectory().createDirectory().failed() || !gpuFile.replaceWithText(enabled?"on":"off"))
            return juce::Result::fail(juce::String::fromUTF8("无法保存 GPU 加速设置。"));
        return juce::Result::ok();
    }
    juce::String current() {
        const auto now=juce::Time::getMillisecondCounterHiRes();
        if (now>=nextRead) {
            const auto text=file.loadFileAsString().trim();
            mode=text=="light" || text=="system" ? text : "dark";
            nextRead=now+1000.;
        }
        return mode;
    }

    juce::Result save(const juce::String& choice) {
        if (choice!="dark" && choice!="light" && choice!="system")
            return juce::Result::fail(juce::String::fromUTF8("无效的主题选项。"));
        if (file.getParentDirectory().createDirectory().failed() || !file.replaceWithText(choice))
            return juce::Result::fail(juce::String::fromUTF8("无法保存主题设置。"));
        mode=choice;
        nextRead=juce::Time::getMillisecondCounterHiRes()+1000.;
        return juce::Result::ok();
    }

    static bool usesDarkPalette(const juce::String& choice, bool systemDark) {
        return choice=="system" ? systemDark : choice!="light";
    }

private:
    const juce::File gpuFile=rigLoomDataFolder().getChildFile("gpu.txt");
    const juce::File file=rigLoomDataFolder().getChildFile("appearance.txt");
    juce::String mode="dark";
    double nextRead=0.;
};
}
