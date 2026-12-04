#pragma once
#include <juce_events/juce_events.h>
#include <memory>
#include <thread>

namespace vstools {
class PresetLibrary final : public juce::ChangeBroadcaster {
public:
    struct Index {
        juce::File folder;
        juce::StringArray files; // Paths relative to folder, including the extension.
        juce::String error;
        bool ready = false;
    };

    PresetLibrary();
    PresetLibrary(juce::File defaultFolder, juce::File preferenceFile);
    ~PresetLibrary() override;
    std::shared_ptr<const Index> snapshot() const;
    juce::Result selectFolder(const juce::File&);
    static juce::Result writeNew(const juce::File& target,const juce::String& xml,const juce::File& original);
    void refresh();
    const juce::File defaultFolder;

private:
    void run();
    juce::File preference;
    mutable juce::CriticalSection lock;
    std::shared_ptr<const Index> index;
    std::atomic<uint64_t> requested{1};
    std::atomic<bool> stopping{false};
    juce::WaitableEvent wake;
    std::thread worker;
};
}
